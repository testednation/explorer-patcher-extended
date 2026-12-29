#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace ep_chrome_theme
{
    struct RgbColor
    {
        uint8_t r = 0;
        uint8_t g = 0;
        uint8_t b = 0;
        uint8_t a = 255;
        bool specified = false;
    };

    struct HslTint
    {
        double h = -1.0; // -1 means unchanged, [0..1] overrides hue
        double s = -1.0; // -1 means unchanged, [0..0.5] desaturates, [0.5..1] saturates
        double l = -1.0; // -1 means unchanged, [0..0.5] darkens, [0.5..1] lightens
        bool specified = false;
    };

    struct ThemeData
    {
        std::string name = "System / Classic Chrome";
        bool isCustom = false;
        bool isDark = false;

        // Resolved palette
        RgbColor frame              = { 222, 225, 230, 255, true };
        RgbColor frameInactive      = { 232, 234, 237, 255, true };
        RgbColor toolbar            = { 255, 255, 255, 255, true };
        RgbColor tabBackground      = { 222, 225, 230, 255, true };
        RgbColor tabHover           = { 238, 241, 246, 255, true };
        RgbColor tabText            = { 32,  33,  36,  255, true };
        RgbColor tabBackgroundText  = { 60,  64,  67,  255, true };
        RgbColor bookmarkText       = { 60,  64,  67,  255, true };
        RgbColor bookmarkHover      = { 232, 234, 237, 255, true };
        RgbColor separator          = { 218, 220, 224, 255, true };
        RgbColor accent             = { 26,  115, 232, 255, true };
        RgbColor buttonIcon         = { 95,  99,  104, 255, true };

        // Optional Chromium HSL tints
        HslTint tintFrame;
        HslTint tintButtons;
        HslTint tintBackgroundTab;

        // Raw encoded PNG/JPEG/BMP bytes extracted from .crx / .zip / unpacked folder
        std::vector<uint8_t> imgFrame;
        std::vector<uint8_t> imgFrameInactive;
        std::vector<uint8_t> imgToolbar;
        std::vector<uint8_t> imgTabBackground;

        // Image paths from manifest.json (relative)
        std::string imgFramePath;
        std::string imgFrameInactivePath;
        std::string imgToolbarPath;
        std::string imgTabBackgroundPath;
    };

    enum BuiltinPreset : uint32_t
    {
        PresetSystemChrome    = 0,
        PresetChromeDark      = 1,
        PresetCloverGreen     = 2,
        PresetOceanBlue       = 3,
        PresetSunsetRose      = 4,
        PresetMidnightContrast = 5,
        PresetCustomCrx       = 6
    };

    // -------------------------------------------------------------------------
    // Chromium-compatible HSL Tint Math
    // -------------------------------------------------------------------------
    inline uint8_t ClampByte(double v)
    {
        if (v < 0.0) return 0;
        if (v > 255.0) return 255;
        return static_cast<uint8_t>(v + 0.5);
    }

    inline RgbColor ApplyHslTint(RgbColor c, const HslTint& tint)
    {
        if (!tint.specified) return c;

        double r = c.r / 255.0;
        double g = c.g / 255.0;
        double b = c.b / 255.0;

        double maxC = (std::max)({ r, g, b });
        double minC = (std::min)({ r, g, b });
        double h = 0.0, s = 0.0, l = (maxC + minC) * 0.5;
        double d = maxC - minC;

        if (d > 1e-9)
        {
            s = (l > 0.5) ? d / (2.0 - maxC - minC) : d / (maxC + minC);
            if (maxC == r)
                h = (g - b) / d + (g < b ? 6.0 : 0.0);
            else if (maxC == g)
                h = (b - r) / d + 2.0;
            else
                h = (r - g) / d + 4.0;
            h /= 6.0;
        }

        if (tint.h >= 0.0)
            h = tint.h;
        if (tint.s >= 0.0)
        {
            if (tint.s <= 0.5)
                s *= (tint.s / 0.5);
            else
                s += (1.0 - s) * ((tint.s - 0.5) / 0.5);
        }
        if (tint.l >= 0.0)
        {
            if (tint.l <= 0.5)
                l *= (tint.l / 0.5);
            else
                l += (1.0 - l) * ((tint.l - 0.5) / 0.5);
        }

        h = std::clamp(h, 0.0, 1.0);
        s = std::clamp(s, 0.0, 1.0);
        l = std::clamp(l, 0.0, 1.0);

        auto hue2rgb = [](double p, double q, double t) -> double
        {
            if (t < 0.0) t += 1.0;
            if (t > 1.0) t -= 1.0;
            if (t < 1.0 / 6.0) return p + (q - p) * 6.0 * t;
            if (t < 0.5)       return q;
            if (t < 2.0 / 3.0) return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
            return p;
        };

        double outR = l, outG = l, outB = l;
        if (s > 1e-9)
        {
            double q = (l < 0.5) ? (l * (1.0 + s)) : (l + s - l * s);
            double p = 2.0 * l - q;
            outR = hue2rgb(p, q, h + 1.0 / 3.0);
            outG = hue2rgb(p, q, h);
            outB = hue2rgb(p, q, h - 1.0 / 3.0);
        }

        RgbColor res;
        res.r = ClampByte(outR * 255.0);
        res.g = ClampByte(outG * 255.0);
        res.b = ClampByte(outB * 255.0);
        res.a = c.a;
        res.specified = true;
        return res;
    }

    inline double RelativeLuminance(const RgbColor& c)
    {
        return (0.299 * c.r + 0.587 * c.g + 0.114 * c.b) / 255.0;
    }

    inline RgbColor BlendRgb(const RgbColor& a, const RgbColor& b, double t)
    {
        t = std::clamp(t, 0.0, 1.0);
        RgbColor out;
        out.r = ClampByte(a.r * (1.0 - t) + b.r * t);
        out.g = ClampByte(a.g * (1.0 - t) + b.g * t);
        out.b = ClampByte(a.b * (1.0 - t) + b.b * t);
        out.a = 255;
        out.specified = true;
        return out;
    }

    inline ThemeData BuildBuiltinPreset(uint32_t preset, bool systemDark)
    {
        ThemeData t;
        switch (preset)
        {
        case PresetChromeDark:
            t.name              = "Chrome Dark Slate";
            t.isDark            = true;
            t.frame             = { 32,  33,  36,  255, true };
            t.frameInactive     = { 41,  42,  45,  255, true };
            t.toolbar           = { 53,  54,  58,  255, true };
            t.tabBackground     = { 32,  33,  36,  255, true };
            t.tabHover          = { 46,  48,  52,  255, true };
            t.tabText           = { 241, 243, 244, 255, true };
            t.tabBackgroundText = { 189, 193, 198, 255, true };
            t.bookmarkText      = { 232, 234, 237, 255, true };
            t.bookmarkHover     = { 71,  73,  78,  255, true };
            t.separator         = { 74,  76,  82,  255, true };
            t.accent            = { 138, 180, 248, 255, true };
            t.buttonIcon        = { 189, 193, 198, 255, true };
            return t;

        case PresetCloverGreen:
            t.name              = "Clover Classic Green";
            t.isDark            = false;
            t.frame             = { 196, 224, 196, 255, true };
            t.frameInactive     = { 216, 235, 216, 255, true };
            t.toolbar           = { 245, 251, 245, 255, true };
            t.tabBackground     = { 176, 212, 176, 255, true };
            t.tabHover          = { 212, 236, 212, 255, true };
            t.tabText           = { 22,  58,  26,  255, true };
            t.tabBackgroundText = { 38,  82,  42,  255, true };
            t.bookmarkText      = { 28,  66,  32,  255, true };
            t.bookmarkHover     = { 216, 238, 216, 255, true };
            t.separator         = { 170, 206, 172, 255, true };
            t.accent            = { 46,  139, 87,  255, true };
            t.buttonIcon        = { 46,  104, 52,  255, true };
            return t;

        case PresetOceanBlue:
            t.name              = "Ocean Blue";
            t.isDark            = true;
            t.frame             = { 22,  52,  86,  255, true };
            t.frameInactive     = { 32,  64,  98,  255, true };
            t.toolbar           = { 34,  76,  120, 255, true };
            t.tabBackground     = { 24,  58,  94,  255, true };
            t.tabHover          = { 42,  88,  136, 255, true };
            t.tabText           = { 240, 248, 255, 255, true };
            t.tabBackgroundText = { 186, 214, 242, 255, true };
            t.bookmarkText      = { 230, 242, 255, 255, true };
            t.bookmarkHover     = { 50,  98,  148, 255, true };
            t.separator         = { 60,  106, 152, 255, true };
            t.accent            = { 102, 194, 255, 255, true };
            t.buttonIcon        = { 200, 224, 248, 255, true };
            return t;

        case PresetSunsetRose:
            t.name              = "Sunset Rose";
            t.isDark            = true;
            t.frame             = { 72,  28,  46,  255, true };
            t.frameInactive     = { 86,  38,  58,  255, true };
            t.toolbar           = { 104, 42,  66,  255, true };
            t.tabBackground     = { 82,  32,  52,  255, true };
            t.tabHover          = { 118, 52,  78,  255, true };
            t.tabText           = { 255, 242, 246, 255, true };
            t.tabBackgroundText = { 236, 196, 210, 255, true };
            t.bookmarkText      = { 252, 232, 238, 255, true };
            t.bookmarkHover     = { 132, 60,  88,  255, true };
            t.separator         = { 136, 68,  94,  255, true };
            t.accent            = { 255, 138, 174, 255, true };
            t.buttonIcon        = { 244, 206, 218, 255, true };
            return t;

        case PresetMidnightContrast:
            t.name              = "High Contrast Midnight";
            t.isDark            = true;
            t.frame             = { 12,  12,  14,  255, true };
            t.frameInactive     = { 20,  20,  24,  255, true };
            t.toolbar           = { 26,  28,  32,  255, true };
            t.tabBackground     = { 14,  14,  18,  255, true };
            t.tabHover          = { 36,  40,  48,  255, true };
            t.tabText           = { 255, 255, 255, 255, true };
            t.tabBackgroundText = { 180, 192, 206, 255, true };
            t.bookmarkText      = { 242, 246, 252, 255, true };
            t.bookmarkHover     = { 44,  52,  64,  255, true };
            t.separator         = { 0,   196, 240, 255, true };
            t.accent            = { 0,   212, 255, 255, true };
            t.buttonIcon        = { 0,   212, 255, 255, true };
            return t;

        case PresetSystemChrome:
        default:
            if (systemDark)
            {
                t = BuildBuiltinPreset(PresetChromeDark, true);
                t.name = "System / Classic Chrome (Dark)";
                return t;
            }
            t.name = "System / Classic Chrome (Light)";
            t.isDark = false;
            return t;
        }
    }

    // -------------------------------------------------------------------------
    // Minimal Pure C++ RFC 1951 Deflate Inflater + ZIP / CRX2 / CRX3 Reader
    // -------------------------------------------------------------------------
    namespace detail
    {
        struct BitReader
        {
            const uint8_t* data = nullptr;
            size_t size = 0;
            size_t pos = 0;
            uint32_t bitBuf = 0;
            int bitCnt = 0;

            bool EnsureBits(int n)
            {
                while (bitCnt < n)
                {
                    if (pos >= size) return false;
                    bitBuf |= static_cast<uint32_t>(data[pos++]) << bitCnt;
                    bitCnt += 8;
                }
                return true;
            }

            bool ReadBits(int n, uint32_t& out)
            {
                if (n == 0) { out = 0; return true; }
                if (!EnsureBits(n)) return false;
                out = bitBuf & ((1u << n) - 1u);
                bitBuf >>= n;
                bitCnt -= n;
                return true;
            }

            void AlignByte()
            {
                int drop = bitCnt & 7;
                bitBuf >>= drop;
                bitCnt -= drop;
            }

            bool ReadRawBytes(uint8_t* dst, size_t len)
            {
                AlignByte();
                while (len > 0 && bitCnt >= 8)
                {
                    *dst++ = static_cast<uint8_t>(bitBuf & 0xFFu);
                    bitBuf >>= 8;
                    bitCnt -= 8;
                    --len;
                }
                if (pos + len > size) return false;
                if (len > 0)
                {
                    std::memcpy(dst, data + pos, len);
                    pos += len;
                }
                return true;
            }
        };

        struct HuffmanTable
        {
            static constexpr int kMaxBits = 15;
            std::array<int, kMaxBits + 1> count{};
            std::vector<uint16_t> symbols;

            bool Build(const uint8_t* lengths, int numSymbols)
            {
                count.fill(0);
                for (int i = 0; i < numSymbols; ++i)
                {
                    if (lengths[i] > kMaxBits) return false;
                    count[lengths[i]]++;
                }
                if (count[0] == numSymbols)
                {
                    symbols.clear();
                    return true;
                }

                int left = 1;
                for (int len = 1; len <= kMaxBits; ++len)
                {
                    left <<= 1;
                    left -= count[len];
                    if (left < 0) return false;
                }

                std::array<int, kMaxBits + 1> offsets{};
                for (int len = 1; len < kMaxBits; ++len)
                    offsets[len + 1] = offsets[len] + count[len];

                symbols.assign(static_cast<size_t>(numSymbols), 0);
                for (int sym = 0; sym < numSymbols; ++sym)
                {
                    if (lengths[sym] != 0)
                        symbols[static_cast<size_t>(offsets[lengths[sym]]++)] = static_cast<uint16_t>(sym);
                }
                return true;
            }

            bool Decode(BitReader& br, uint16_t& outSym) const
            {
                int code = 0;
                int first = 0;
                int index = 0;
                for (int len = 1; len <= kMaxBits; ++len)
                {
                    uint32_t bit = 0;
                    if (!br.ReadBits(1, bit)) return false;
                    code |= static_cast<int>(bit);
                    int c = count[len];
                    if (code - c < first)
                    {
                        size_t idx = static_cast<size_t>(index + (code - first));
                        if (idx >= symbols.size()) return false;
                        outSym = symbols[idx];
                        return true;
                    }
                    index += c;
                    first += c;
                    first <<= 1;
                    code <<= 1;
                }
                return false;
            }
        };

        inline bool InflateRaw(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& out, size_t maxOutput = 32u * 1024u * 1024u)
        {
            static constexpr uint16_t kLenBase[29] = {
                3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
                35,43,51,59,67,83,99,115,131,163,195,227,258
            };
            static constexpr uint8_t kLenExtra[29] = {
                0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,
                3,3,3,3,4,4,4,4,5,5,5,5,0
            };
            static constexpr uint16_t kDistBase[30] = {
                1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,
                257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
            };
            static constexpr uint8_t kDistExtra[30] = {
                0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,
                7,7,8,8,9,9,10,10,11,11,12,12,13,13
            };
            static constexpr uint8_t kCodeLenOrder[19] = {
                16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
            };

            out.clear();
            BitReader br{ src, srcLen, 0, 0, 0 };

            uint32_t bfinal = 0;
            do
            {
                uint32_t btype = 0;
                if (!br.ReadBits(1, bfinal) || !br.ReadBits(2, btype))
                    return false;

                if (btype == 0)
                {
                    uint8_t hdr[4] = {};
                    if (!br.ReadRawBytes(hdr, 4)) return false;
                    uint16_t len  = static_cast<uint16_t>(hdr[0] | (hdr[1] << 8));
                    uint16_t nlen = static_cast<uint16_t>(hdr[2] | (hdr[3] << 8));
                    if (static_cast<uint16_t>(~len) != nlen) return false;
                    if (out.size() + len > maxOutput) return false;
                    size_t oldSz = out.size();
                    out.resize(oldSz + len);
                    if (len > 0 && !br.ReadRawBytes(out.data() + oldSz, len))
                        return false;
                }
                else if (btype == 1 || btype == 2)
                {
                    HuffmanTable litLenTab, distTab;
                    if (btype == 1)
                    {
                        uint8_t ll[288];
                        for (int i = 0; i <= 143; ++i) ll[i] = 8;
                        for (int i = 144; i <= 255; ++i) ll[i] = 9;
                        for (int i = 256; i <= 279; ++i) ll[i] = 7;
                        for (int i = 280; i <= 287; ++i) ll[i] = 8;
                        uint8_t dl[32];
                        std::fill(std::begin(dl), std::end(dl), static_cast<uint8_t>(5));
                        if (!litLenTab.Build(ll, 288) || !distTab.Build(dl, 32))
                            return false;
                    }
                    else
                    {
                        uint32_t hlit = 0, hdist = 0, hclen = 0;
                        if (!br.ReadBits(5, hlit) || !br.ReadBits(5, hdist) || !br.ReadBits(4, hclen))
                            return false;
                        int numLit = static_cast<int>(hlit) + 257;
                        int numDist = static_cast<int>(hdist) + 1;
                        int numCodeLen = static_cast<int>(hclen) + 4;
                        if (numLit > 286 || numDist > 30) return false;

                        uint8_t codeLens[19] = {};
                        for (int i = 0; i < numCodeLen; ++i)
                        {
                            uint32_t v = 0;
                            if (!br.ReadBits(3, v)) return false;
                            codeLens[kCodeLenOrder[i]] = static_cast<uint8_t>(v);
                        }
                        HuffmanTable codeLenTab;
                        if (!codeLenTab.Build(codeLens, 19)) return false;

                        std::vector<uint8_t> lengths(static_cast<size_t>(numLit + numDist), 0);
                        int idx = 0;
                        while (idx < numLit + numDist)
                        {
                            uint16_t sym = 0;
                            if (!codeLenTab.Decode(br, sym)) return false;
                            if (sym < 16)
                            {
                                lengths[static_cast<size_t>(idx++)] = static_cast<uint8_t>(sym);
                            }
                            else if (sym == 16)
                            {
                                if (idx == 0) return false;
                                uint32_t rep = 0;
                                if (!br.ReadBits(2, rep)) return false;
                                rep += 3;
                                uint8_t prev = lengths[static_cast<size_t>(idx - 1)];
                                if (idx + static_cast<int>(rep) > numLit + numDist) return false;
                                for (uint32_t k = 0; k < rep; ++k) lengths[static_cast<size_t>(idx++)] = prev;
                            }
                            else if (sym == 17)
                            {
                                uint32_t rep = 0;
                                if (!br.ReadBits(3, rep)) return false;
                                rep += 3;
                                if (idx + static_cast<int>(rep) > numLit + numDist) return false;
                                for (uint32_t k = 0; k < rep; ++k) lengths[static_cast<size_t>(idx++)] = 0;
                            }
                            else if (sym == 18)
                            {
                                uint32_t rep = 0;
                                if (!br.ReadBits(7, rep)) return false;
                                rep += 11;
                                if (idx + static_cast<int>(rep) > numLit + numDist) return false;
                                for (uint32_t k = 0; k < rep; ++k) lengths[static_cast<size_t>(idx++)] = 0;
                            }
                            else
                            {
                                return false;
                            }
                        }

                        if (!litLenTab.Build(lengths.data(), numLit) ||
                            !distTab.Build(lengths.data() + numLit, numDist))
                            return false;
                    }

                    for (;;)
                    {
                        uint16_t sym = 0;
                        if (!litLenTab.Decode(br, sym)) return false;
                        if (sym < 256)
                        {
                            if (out.size() + 1 > maxOutput) return false;
                            out.push_back(static_cast<uint8_t>(sym));
                        }
                        else if (sym == 256)
                        {
                            break;
                        }
                        else if (sym <= 285)
                        {
                            int lenIdx = sym - 257;
                            uint32_t extraLen = 0;
                            if (kLenExtra[lenIdx] && !br.ReadBits(kLenExtra[lenIdx], extraLen))
                                return false;
                            size_t length = static_cast<size_t>(kLenBase[lenIdx] + extraLen);

                            uint16_t distSym = 0;
                            if (!distTab.Decode(br, distSym) || distSym >= 30)
                                return false;
                            uint32_t extraDist = 0;
                            if (kDistExtra[distSym] && !br.ReadBits(kDistExtra[distSym], extraDist))
                                return false;
                            size_t dist = static_cast<size_t>(kDistBase[distSym] + extraDist);
                            if (dist == 0 || dist > out.size()) return false;
                            if (out.size() + length > maxOutput) return false;

                            size_t copyPos = out.size() - dist;
                            for (size_t k = 0; k < length; ++k)
                                out.push_back(out[copyPos + k]);
                        }
                        else
                        {
                            return false;
                        }
                    }
                }
                else
                {
                    return false;
                }
            } while (!bfinal);

            return true;
        }

        inline uint16_t ReadLe16(const uint8_t* p)
        {
            return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
        }

        inline uint32_t ReadLe32(const uint8_t* p)
        {
            return static_cast<uint32_t>(p[0]) |
                   (static_cast<uint32_t>(p[1]) << 8) |
                   (static_cast<uint32_t>(p[2]) << 16) |
                   (static_cast<uint32_t>(p[3]) << 24);
        }

        inline std::string NormalizeArchivePath(std::string p)
        {
            for (char& ch : p)
            {
                if (ch == '\\') ch = '/';
                else ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            while (!p.empty() && p.front() == '/') p.erase(p.begin());
            return p;
        }
    } // namespace detail

    // Extract files from a .crx (CRX2/CRX3) or .zip memory buffer into a lowercase-keyed map.
    inline bool ExtractCrxOrZipMemory(
        const uint8_t* buf,
        size_t len,
        std::map<std::string, std::vector<uint8_t>>& outFiles)
    {
        outFiles.clear();
        if (!buf || len < 22) return false;

        size_t zipOffset = 0;
        // Detect CRX2 / CRX3 magic "Cr24"
        if (buf[0] == 'C' && buf[1] == 'r' && buf[2] == '2' && buf[3] == '4')
        {
            uint32_t ver = detail::ReadLe32(buf + 4);
            if (ver == 2 && len >= 16)
            {
                uint32_t pkLen  = detail::ReadLe32(buf + 8);
                uint32_t sigLen = detail::ReadLe32(buf + 12);
                zipOffset = 16ull + pkLen + sigLen;
            }
            else if (ver == 3 && len >= 12)
            {
                uint32_t hdrSize = detail::ReadLe32(buf + 8);
                zipOffset = 12ull + hdrSize;
            }
            else
            {
                return false;
            }
            if (zipOffset >= len) return false;
        }

        const uint8_t* zbuf = buf + zipOffset;
        size_t zlen = len - zipOffset;
        if (zlen < 22) return false;

        // Locate End of Central Directory (PK\x05\x06) scanning backwards up to 65KB + 22
        size_t maxBack = (std::min)(zlen, static_cast<size_t>(65557));
        size_t eocdPos = std::string::npos;
        for (size_t back = 22; back <= maxBack; ++back)
        {
            size_t i = zlen - back;
            if (zbuf[i] == 0x50 && zbuf[i + 1] == 0x4B && zbuf[i + 2] == 0x05 && zbuf[i + 3] == 0x06)
            {
                eocdPos = i;
                break;
            }
        }
        if (eocdPos == std::string::npos) return false;

        uint16_t cdEntries = detail::ReadLe16(zbuf + eocdPos + 10);
        uint32_t cdSize    = detail::ReadLe32(zbuf + eocdPos + 12);
        uint32_t cdOffset  = detail::ReadLe32(zbuf + eocdPos + 16);
        if (static_cast<size_t>(cdOffset) + cdSize > zlen) return false;

        size_t pos = cdOffset;
        for (uint16_t e = 0; e < cdEntries && pos + 46 <= zlen; ++e)
        {
            if (zbuf[pos] != 0x50 || zbuf[pos + 1] != 0x4B || zbuf[pos + 2] != 0x01 || zbuf[pos + 3] != 0x02)
                break;

            uint16_t method    = detail::ReadLe16(zbuf + pos + 10);
            uint32_t compSize  = detail::ReadLe32(zbuf + pos + 20);
            uint32_t uncompSz  = detail::ReadLe32(zbuf + pos + 24);
            uint16_t nameLen   = detail::ReadLe16(zbuf + pos + 28);
            uint16_t extraLen  = detail::ReadLe16(zbuf + pos + 30);
            uint16_t commLen   = detail::ReadLe16(zbuf + pos + 32);
            uint32_t lfhOffset = detail::ReadLe32(zbuf + pos + 42);

            if (pos + 46 + nameLen > zlen) break;
            std::string entryName(reinterpret_cast<const char*>(zbuf + pos + 46), nameLen);
            pos += 46ull + nameLen + extraLen + commLen;

            if (entryName.empty() || entryName.back() == '/') continue;
            if (uncompSz > 32u * 1024u * 1024u) continue;
            if (static_cast<size_t>(lfhOffset) + 30 > zlen) continue;
            if (zbuf[lfhOffset] != 0x50 || zbuf[lfhOffset + 1] != 0x4B ||
                zbuf[lfhOffset + 2] != 0x03 || zbuf[lfhOffset + 3] != 0x04)
                continue;

            uint16_t lfhNameLen  = detail::ReadLe16(zbuf + lfhOffset + 26);
            uint16_t lfhExtraLen = detail::ReadLe16(zbuf + lfhOffset + 28);
            size_t dataOffset = static_cast<size_t>(lfhOffset) + 30 + lfhNameLen + lfhExtraLen;
            if (dataOffset + compSize > zlen) continue;

            std::vector<uint8_t> content;
            if (method == 0)
            {
                content.assign(zbuf + dataOffset, zbuf + dataOffset + compSize);
            }
            else if (method == 8)
            {
                if (!detail::InflateRaw(zbuf + dataOffset, compSize, content))
                    continue;
            }
            else
            {
                continue;
            }

            outFiles[detail::NormalizeArchivePath(entryName)] = std::move(content);
        }

        return !outFiles.empty();
    }

    // -------------------------------------------------------------------------
    // Pure C++ Recursive-Descent JSON Parser for Chrome Theme manifest.json
    // -------------------------------------------------------------------------
    struct JsonValue
    {
        enum class Type { Null, Bool, Number, String, Array, Object };
        Type type = Type::Null;
        bool boolVal = false;
        double numVal = 0.0;
        std::string strVal;
        std::vector<JsonValue> arrVal;
        std::map<std::string, JsonValue> objVal;

        const JsonValue* Get(const std::string& key) const
        {
            if (type != Type::Object) return nullptr;
            auto it = objVal.find(key);
            return (it != objVal.end()) ? &it->second : nullptr;
        }
    };

    namespace json_detail
    {
        struct Parser
        {
            const char* s = nullptr;
            size_t len = 0;
            size_t pos = 0;

            void SkipWs()
            {
                // Skip UTF-8 BOM at start if present
                if (pos == 0 && len >= 3 &&
                    static_cast<uint8_t>(s[0]) == 0xEF &&
                    static_cast<uint8_t>(s[1]) == 0xBB &&
                    static_cast<uint8_t>(s[2]) == 0xBF)
                {
                    pos = 3;
                }
                while (pos < len)
                {
                    char c = s[pos];
                    if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
                    {
                        ++pos;
                    }
                    else if (c == '/' && pos + 1 < len && s[pos + 1] == '/')
                    {
                        pos += 2;
                        while (pos < len && s[pos] != '\n') ++pos;
                    }
                    else if (c == '/' && pos + 1 < len && s[pos + 1] == '*')
                    {
                        pos += 2;
                        while (pos + 1 < len && !(s[pos] == '*' && s[pos + 1] == '/')) ++pos;
                        if (pos + 1 < len) pos += 2;
                    }
                    else break;
                }
            }

            bool ParseString(std::string& out)
            {
                SkipWs();
                if (pos >= len || s[pos] != '"') return false;
                ++pos;
                out.clear();
                while (pos < len)
                {
                    char c = s[pos++];
                    if (c == '"') return true;
                    if (c == '\\')
                    {
                        if (pos >= len) return false;
                        char esc = s[pos++];
                        switch (esc)
                        {
                        case '"':  out.push_back('"'); break;
                        case '\\': out.push_back('\\'); break;
                        case '/':  out.push_back('/'); break;
                        case 'b':  out.push_back('\b'); break;
                        case 'f':  out.push_back('\f'); break;
                        case 'n':  out.push_back('\n'); break;
                        case 'r':  out.push_back('\r'); break;
                        case 't':  out.push_back('\t'); break;
                        case 'u':
                        {
                            if (pos + 4 > len) return false;
                            uint32_t cp = 0;
                            for (int i = 0; i < 4; ++i)
                            {
                                char h = s[pos++];
                                cp <<= 4;
                                if (h >= '0' && h <= '9') cp |= static_cast<uint32_t>(h - '0');
                                else if (h >= 'a' && h <= 'f') cp |= static_cast<uint32_t>(h - 'a' + 10);
                                else if (h >= 'A' && h <= 'F') cp |= static_cast<uint32_t>(h - 'A' + 10);
                                else return false;
                            }
                            if (cp < 0x80)
                            {
                                out.push_back(static_cast<char>(cp));
                            }
                            else if (cp < 0x800)
                            {
                                out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                            }
                            else
                            {
                                out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                            }
                            break;
                        }
                        default:
                            out.push_back(esc);
                            break;
                        }
                    }
                    else
                    {
                        out.push_back(c);
                    }
                }
                return false;
            }

            bool ParseNumber(double& out)
            {
                SkipWs();
                size_t start = pos;
                if (pos < len && (s[pos] == '-' || s[pos] == '+')) ++pos;
                bool digits = false;
                while (pos < len && std::isdigit(static_cast<unsigned char>(s[pos]))) { ++pos; digits = true; }
                if (pos < len && s[pos] == '.')
                {
                    ++pos;
                    while (pos < len && std::isdigit(static_cast<unsigned char>(s[pos]))) { ++pos; digits = true; }
                }
                if (!digits) return false;
                if (pos < len && (s[pos] == 'e' || s[pos] == 'E'))
                {
                    ++pos;
                    if (pos < len && (s[pos] == '+' || s[pos] == '-')) ++pos;
                    while (pos < len && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
                }
                try
                {
                    out = std::stod(std::string(s + start, pos - start));
                    return true;
                }
                catch (...)
                {
                    return false;
                }
            }

            bool ParseValue(JsonValue& out, int depth = 0)
            {
                if (depth > 32) return false;
                SkipWs();
                if (pos >= len) return false;
                char c = s[pos];
                if (c == '"')
                {
                    out.type = JsonValue::Type::String;
                    return ParseString(out.strVal);
                }
                if (c == '{')
                {
                    ++pos;
                    out.type = JsonValue::Type::Object;
                    out.objVal.clear();
                    SkipWs();
                    if (pos < len && s[pos] == '}') { ++pos; return true; }
                    while (pos < len)
                    {
                        std::string key;
                        if (!ParseString(key)) return false;
                        SkipWs();
                        if (pos >= len || s[pos] != ':') return false;
                        ++pos;
                        JsonValue val;
                        if (!ParseValue(val, depth + 1)) return false;
                        out.objVal[std::move(key)] = std::move(val);
                        SkipWs();
                        if (pos < len && s[pos] == ',')
                        {
                            ++pos;
                            SkipWs();
                            if (pos < len && s[pos] == '}') { ++pos; return true; } // tolerate trailing comma
                            continue;
                        }
                        if (pos < len && s[pos] == '}') { ++pos; return true; }
                        return false;
                    }
                    return false;
                }
                if (c == '[')
                {
                    ++pos;
                    out.type = JsonValue::Type::Array;
                    out.arrVal.clear();
                    SkipWs();
                    if (pos < len && s[pos] == ']') { ++pos; return true; }
                    while (pos < len)
                    {
                        JsonValue elem;
                        if (!ParseValue(elem, depth + 1)) return false;
                        out.arrVal.push_back(std::move(elem));
                        SkipWs();
                        if (pos < len && s[pos] == ',')
                        {
                            ++pos;
                            SkipWs();
                            if (pos < len && s[pos] == ']') { ++pos; return true; }
                            continue;
                        }
                        if (pos < len && s[pos] == ']') { ++pos; return true; }
                        return false;
                    }
                    return false;
                }
                if (pos + 4 <= len && std::memcmp(s + pos, "true", 4) == 0)
                {
                    pos += 4;
                    out.type = JsonValue::Type::Bool;
                    out.boolVal = true;
                    return true;
                }
                if (pos + 5 <= len && std::memcmp(s + pos, "false", 5) == 0)
                {
                    pos += 5;
                    out.type = JsonValue::Type::Bool;
                    out.boolVal = false;
                    return true;
                }
                if (pos + 4 <= len && std::memcmp(s + pos, "null", 4) == 0)
                {
                    pos += 4;
                    out.type = JsonValue::Type::Null;
                    return true;
                }
                out.type = JsonValue::Type::Number;
                return ParseNumber(out.numVal);
            }
        };
    } // namespace json_detail

    inline bool ParseJson(const std::string& text, JsonValue& out)
    {
        json_detail::Parser p{ text.data(), text.size(), 0 };
        return p.ParseValue(out, 0);
    }

    inline bool ParseColorArray(const JsonValue* v, RgbColor& out)
    {
        if (!v || v->type != JsonValue::Type::Array || v->arrVal.size() < 3)
            return false;
        if (v->arrVal[0].type != JsonValue::Type::Number ||
            v->arrVal[1].type != JsonValue::Type::Number ||
            v->arrVal[2].type != JsonValue::Type::Number)
            return false;

        out.r = ClampByte(v->arrVal[0].numVal);
        out.g = ClampByte(v->arrVal[1].numVal);
        out.b = ClampByte(v->arrVal[2].numVal);
        if (v->arrVal.size() >= 4 && v->arrVal[3].type == JsonValue::Type::Number)
        {
            double a = v->arrVal[3].numVal;
            out.a = (a <= 1.0) ? ClampByte(a * 255.0) : ClampByte(a);
        }
        else
        {
            out.a = 255;
        }
        out.specified = true;
        return true;
    }

    inline bool ParseTintArray(const JsonValue* v, HslTint& out)
    {
        if (!v || v->type != JsonValue::Type::Array || v->arrVal.size() < 3)
            return false;
        if (v->arrVal[0].type != JsonValue::Type::Number ||
            v->arrVal[1].type != JsonValue::Type::Number ||
            v->arrVal[2].type != JsonValue::Type::Number)
            return false;
        out.h = v->arrVal[0].numVal;
        out.s = v->arrVal[1].numVal;
        out.l = v->arrVal[2].numVal;
        out.specified = true;
        return true;
    }

    inline bool ParseChromeManifestJson(const std::string& manifestJson, ThemeData& outTheme, bool systemDark = false)
    {
        JsonValue root;
        if (!ParseJson(manifestJson, root) || root.type != JsonValue::Type::Object)
            return false;

        const JsonValue* themeObj = root.Get("theme");
        if (!themeObj || themeObj->type != JsonValue::Type::Object)
            return false;

        ThemeData t = BuildBuiltinPreset(PresetSystemChrome, systemDark);
        t.isCustom = true;

        if (const JsonValue* nameVal = root.Get("name"); nameVal && nameVal->type == JsonValue::Type::String && !nameVal->strVal.empty())
            t.name = nameVal->strVal;
        else
            t.name = "Custom Chrome Theme";

        bool hasFrame = false;
        bool hasFrameInactive = false;
        bool hasToolbar = false;
        bool hasTabText = false;
        bool hasTabBgText = false;
        bool hasBookmarkText = false;
        bool hasButtonIcon = false;

        if (const JsonValue* colors = themeObj->Get("colors"); colors && colors->type == JsonValue::Type::Object)
        {
            hasFrame         = ParseColorArray(colors->Get("frame"), t.frame);
            hasFrameInactive = ParseColorArray(colors->Get("frame_inactive"), t.frameInactive);
            hasToolbar       = ParseColorArray(colors->Get("toolbar"), t.toolbar);
            hasTabText       = ParseColorArray(colors->Get("tab_text"), t.tabText);
            hasTabBgText     = ParseColorArray(colors->Get("tab_background_text"), t.tabBackgroundText);
            hasBookmarkText  = ParseColorArray(colors->Get("bookmark_text"), t.bookmarkText);
            hasButtonIcon    = ParseColorArray(colors->Get("toolbar_button_icon"), t.buttonIcon);
            if (!hasButtonIcon)
                hasButtonIcon = ParseColorArray(colors->Get("button_background"), t.buttonIcon);
        }

        if (const JsonValue* tints = themeObj->Get("tints"); tints && tints->type == JsonValue::Type::Object)
        {
            ParseTintArray(tints->Get("frame"), t.tintFrame);
            ParseTintArray(tints->Get("buttons"), t.tintButtons);
            ParseTintArray(tints->Get("background_tab"), t.tintBackgroundTab);
        }

        if (const JsonValue* images = themeObj->Get("images"); images && images->type == JsonValue::Type::Object)
        {
            if (const JsonValue* v = images->Get("theme_frame"); v && v->type == JsonValue::Type::String)
                t.imgFramePath = v->strVal;
            if (const JsonValue* v = images->Get("theme_frame_inactive"); v && v->type == JsonValue::Type::String)
                t.imgFrameInactivePath = v->strVal;
            if (const JsonValue* v = images->Get("theme_toolbar"); v && v->type == JsonValue::Type::String)
                t.imgToolbarPath = v->strVal;
            if (const JsonValue* v = images->Get("theme_tab_background"); v && v->type == JsonValue::Type::String)
                t.imgTabBackgroundPath = v->strVal;
        }

        // Apply tints if explicit colors were omitted
        if (!hasFrame && t.tintFrame.specified)
            t.frame = ApplyHslTint(t.frame, t.tintFrame);
        if (!hasFrameInactive)
            t.frameInactive = BlendRgb(t.frame, RgbColor{ 255, 255, 255, 255, true }, 0.14);
        if (!hasToolbar)
            t.toolbar = BlendRgb(t.frame, RgbColor{ 255, 255, 255, 255, true }, RelativeLuminance(t.frame) < 0.45 ? 0.12 : 0.72);

        t.isDark = RelativeLuminance(t.toolbar) < 0.48;

        t.tabBackground = BlendRgb(t.frame, t.toolbar, 0.22);
        if (t.tintBackgroundTab.specified)
            t.tabBackground = ApplyHslTint(t.tabBackground, t.tintBackgroundTab);
        t.tabHover      = BlendRgb(t.tabBackground, t.toolbar, 0.45);
        t.bookmarkHover = BlendRgb(t.toolbar, t.isDark ? RgbColor{ 255, 255, 255, 255, true } : RgbColor{ 0, 0, 0, 255, true }, 0.12);
        t.separator     = BlendRgb(t.toolbar, t.isDark ? RgbColor{ 255, 255, 255, 255, true } : RgbColor{ 0, 0, 0, 255, true }, 0.18);

        if (!hasTabText)
            t.tabText = t.isDark ? RgbColor{ 242, 244, 248, 255, true } : RgbColor{ 32, 33, 36, 255, true };
        if (!hasTabBgText)
            t.tabBackgroundText = (RelativeLuminance(t.frame) < 0.48)
                ? RgbColor{ 226, 232, 240, 255, true }
                : RgbColor{ 48, 52, 56, 255, true };
        if (!hasBookmarkText)
            t.bookmarkText = t.tabText;
        if (!hasButtonIcon)
            t.buttonIcon = t.tintButtons.specified ? ApplyHslTint(t.bookmarkText, t.tintButtons) : t.bookmarkText;

        t.accent = t.isDark ? RgbColor{ 138, 180, 248, 255, true } : RgbColor{ 26, 115, 232, 255, true };

        outTheme = std::move(t);
        return true;
    }

    // Load a complete ThemeData from a .crx or .zip byte buffer in memory.
    inline bool LoadChromeThemeFromCrxOrZipMemory(
        const uint8_t* data,
        size_t len,
        ThemeData& outTheme,
        bool systemDark = false)
    {
        std::map<std::string, std::vector<uint8_t>> files;
        if (!ExtractCrxOrZipMemory(data, len, files))
            return false;

        // Find manifest.json (either at root or inside a single top-level directory)
        std::string manifestKey;
        std::string prefix;
        auto it = files.find("manifest.json");
        if (it != files.end())
        {
            manifestKey = it->first;
        }
        else
        {
            for (const auto& kv : files)
            {
                if (kv.first.size() > 14 &&
                    kv.first.compare(kv.first.size() - 14, 14, "/manifest.json") == 0)
                {
                    manifestKey = kv.first;
                    prefix = kv.first.substr(0, kv.first.size() - 13); // includes trailing '/'
                    break;
                }
            }
        }
        if (manifestKey.empty())
            return false;

        const auto& mBytes = files[manifestKey];
        std::string manifestText(reinterpret_cast<const char*>(mBytes.data()), mBytes.size());
        if (!ParseChromeManifestJson(manifestText, outTheme, systemDark))
            return false;

        auto loadImg = [&](const std::string& rel, std::vector<uint8_t>& dst)
        {
            if (rel.empty()) return;
            std::string norm = detail::NormalizeArchivePath(rel);
            auto f = files.find(prefix + norm);
            if (f == files.end() && !prefix.empty())
                f = files.find(norm);
            if (f != files.end())
                dst = f->second;
        };

        loadImg(outTheme.imgFramePath, outTheme.imgFrame);
        loadImg(outTheme.imgFrameInactivePath, outTheme.imgFrameInactive);
        loadImg(outTheme.imgToolbarPath, outTheme.imgToolbar);
        loadImg(outTheme.imgTabBackgroundPath, outTheme.imgTabBackground);
        return true;
    }
} // namespace ep_chrome_theme

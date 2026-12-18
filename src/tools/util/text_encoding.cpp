// SPDX-License-Identifier: Apache-2.0
#include <mcp/tools/util/text_encoding.hpp>
#include <mcp/tools/util/utf8.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif

namespace mcp::tools::util {

namespace {

constexpr std::string_view kBomUtf8    = "\xEF\xBB\xBF";
constexpr std::string_view kBomUtf16Le = "\xFF\xFE";
constexpr std::string_view kBomUtf16Be = "\xFE\xFF";

constexpr bool starts_with(std::string_view s, std::string_view p) noexcept {
    return s.size() >= p.size() && s.substr(0, p.size()) == p;
}

// BOM-less UTF-16 (ASCII-heavy, the shape of redirected tool output on
// Windows): one byte lane of each 16-bit unit is nearly all NUL and the other
// is nearly NUL-free. Anything else with NULs stays binary.
std::optional<TextEncoding> sniff_utf16_no_bom(std::string_view b) noexcept {
    if (b.size() < 4 || (b.size() % 2) != 0) return std::nullopt;
    std::size_t even_nul = 0, odd_nul = 0;
    const std::size_t n = b.size() / 2;
    for (std::size_t i = 0; i < b.size(); i += 2) {
        if (b[i] == '\0') ++even_nul;
        if (b[i + 1] == '\0') ++odd_nul;
    }
    if (odd_nul * 10 >= n * 3 && even_nul * 20 <= n) return TextEncoding::Utf16Le;
    if (even_nul * 10 >= n * 3 && odd_nul * 20 <= n) return TextEncoding::Utf16Be;
    return std::nullopt;
}

void append_utf8(std::string& out, char32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

std::string utf16_to_utf8(std::string_view b, bool le) {
    std::string out;
    out.reserve(b.size());
    auto unit = [&](std::size_t i) -> std::uint32_t {
        const auto lo = static_cast<std::uint32_t>(static_cast<unsigned char>(b[i]));
        const auto hi = static_cast<std::uint32_t>(static_cast<unsigned char>(b[i + 1]));
        return le ? (lo | (hi << 8)) : ((lo << 8) | hi);
    };
    for (std::size_t i = 0; i + 1 < b.size(); i += 2) {
        const std::uint32_t u = unit(i);
        if (u >= 0xD800 && u <= 0xDBFF) {
            if (i + 3 < b.size()) {
                const std::uint32_t lo = unit(i + 2);
                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                    append_utf8(out, 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00));
                    i += 2;
                    continue;
                }
            }
            append_utf8(out, 0xFFFD);
        } else if (u >= 0xDC00 && u <= 0xDFFF) {
            append_utf8(out, 0xFFFD);
        } else {
            append_utf8(out, u);
        }
    }
    if (b.size() % 2 != 0) append_utf8(out, 0xFFFD);
    return out;
}

std::string utf8_to_utf16(std::string_view s, bool le) {
    std::string out;
    out.reserve(s.size() * 2);
    auto put = [&](std::uint32_t u) {
        if (le) {
            out.push_back(static_cast<char>(u & 0xFF));
            out.push_back(static_cast<char>((u >> 8) & 0xFF));
        } else {
            out.push_back(static_cast<char>((u >> 8) & 0xFF));
            out.push_back(static_cast<char>(u & 0xFF));
        }
    };
    std::size_t i = 0;
    while (i < s.size()) {
        const auto c = static_cast<unsigned char>(s[i]);
        char32_t cp = 0;
        int extra = 0;
        if (c < 0x80)              { cp = c; extra = 0; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1Fu; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0Fu; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07u; extra = 3; }
        else { put(0xFFFD); ++i; continue; }
        if (i + static_cast<std::size_t>(extra) >= s.size()) { put(0xFFFD); ++i; continue; }
        bool ok = true;
        for (int k = 1; k <= extra; ++k) {
            const auto d = static_cast<unsigned char>(s[i + static_cast<std::size_t>(k)]);
            if ((d & 0xC0) != 0x80) { ok = false; break; }
            cp = (cp << 6) | (d & 0x3F);
        }
        if (!ok) { put(0xFFFD); ++i; continue; }
        i += static_cast<std::size_t>(extra) + 1;
        if (cp >= 0x10000) {
            const char32_t v = cp - 0x10000;
            put(0xD800 + (v >> 10));
            put(0xDC00 + (v & 0x3FF));
        } else if (cp >= 0xD800 && cp <= 0xDFFF) {
            put(0xFFFD);
        } else {
            put(static_cast<std::uint32_t>(cp));
        }
    }
    return out;
}

#ifdef _WIN32
// Code-page bytes → UTF-8. MB_ERR_INVALID_CHARS first: a buffer that is not
// valid in `cp` (e.g. random Latin-1 hit against CP936) must be reported, not
// silently turned into '?'. Falls back to the permissive conversion, then to
// U+FFFD sanitising, so a decode never fails outright.
std::string cp_to_utf8(std::string_view s, UINT cp, bool* ok) {
    if (ok) *ok = true;
    if (s.empty()) return {};
    int wlen = ::MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, s.data(),
                                     static_cast<int>(s.size()), nullptr, 0);
    if (wlen <= 0)
        wlen = ::MultiByteToWideChar(cp, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (wlen <= 0) { if (ok) *ok = false; return {}; }
    std::wstring w(static_cast<std::size_t>(wlen), L'\0');
    ::MultiByteToWideChar(cp, 0, s.data(), static_cast<int>(s.size()), w.data(), wlen);
    int u8 = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), wlen, nullptr, 0, nullptr, nullptr);
    if (u8 <= 0) { if (ok) *ok = false; return {}; }
    std::string out(static_cast<std::size_t>(u8), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.data(), wlen, out.data(), u8, nullptr, nullptr);
    return out;
}

// UTF-8 → code-page bytes. `*lossy` is set when any character had no
// representation (WideCharToMultiByte substituted the default character).
std::string utf8_to_cp(std::string_view s, UINT cp, bool* lossy) {
    if (lossy) *lossy = false;
    if (s.empty()) return {};
    int wlen = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                     nullptr, 0);
    if (wlen <= 0) { if (lossy) *lossy = true; return {}; }
    std::wstring w(static_cast<std::size_t>(wlen), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), wlen);
    BOOL used_default = FALSE;
    int n = ::WideCharToMultiByte(cp, WC_NO_BEST_FIT_CHARS, w.data(), wlen, nullptr, 0,
                                  nullptr, &used_default);
    if (n <= 0) { if (lossy) *lossy = true; return {}; }
    std::string out(static_cast<std::size_t>(n), '\0');
    used_default = FALSE;
    ::WideCharToMultiByte(cp, WC_NO_BEST_FIT_CHARS, w.data(), wlen, out.data(), n,
                          nullptr, &used_default);
    if (used_default && lossy) *lossy = true;
    return out;
}
#endif

bool has_non_ascii(std::string_view s) noexcept {
    for (const unsigned char c : s) if (c >= 0x80) return true;
    return false;
}

std::string lower_ascii(std::string_view s) {
    std::string out(s);
    for (auto& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string_view file_extension(std::string_view path) {
    const auto slash = path.find_last_of("/\\");
    const auto dot = path.find_last_of('.');
    if (dot == std::string_view::npos) return {};
    if (slash != std::string_view::npos && dot < slash) return {};
    return path.substr(dot);
}

bool batch_sets_codepage(std::string_view s) noexcept {
    // Look only at the first few lines: a chcp buried in an echo isn't a switch.
    for (int line = 0; line < 5 && !s.empty(); ++line) {
        const auto nl = s.find('\n');
        std::string l(s.substr(0, nl));
        s = (nl == std::string_view::npos) ? std::string_view{} : s.substr(nl + 1);
        for (auto& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (l.find("chcp") != std::string::npos) return true;
    }
    return false;
}

} // namespace

bool is_powershell_script_path(std::string_view path) noexcept {
    const auto ext = lower_ascii(file_extension(path));
    return ext == ".ps1" || ext == ".psm1" || ext == ".psd1";
}

bool is_batch_script_path(std::string_view path) noexcept {
    const auto ext = lower_ascii(file_extension(path));
    return ext == ".cmd" || ext == ".bat";
}

std::optional<TextEncoding> detect_text_encoding(std::string_view b) noexcept {
    // UTF-32 BOMs are binary to us (not supported; don't pretend UTF-16).
    if (b.size() >= 4) {
        const auto b0 = static_cast<unsigned char>(b[0]);
        const auto b1 = static_cast<unsigned char>(b[1]);
        const auto b2 = static_cast<unsigned char>(b[2]);
        const auto b3 = static_cast<unsigned char>(b[3]);
        if (b0 == 0xFF && b1 == 0xFE && b2 == 0x00 && b3 == 0x00) return std::nullopt;
        if (b0 == 0x00 && b1 == 0x00 && b2 == 0xFE && b3 == 0xFF) return std::nullopt;
    }
    if (starts_with(b, kBomUtf8)) return TextEncoding::Utf8Bom;
    if (starts_with(b, kBomUtf16Le)) return TextEncoding::Utf16Le;
    if (starts_with(b, kBomUtf16Be)) return TextEncoding::Utf16Be;
    if (b.find('\0') != std::string_view::npos) return sniff_utf16_no_bom(b);
    if (is_valid_utf8(b)) return TextEncoding::Utf8;
    return TextEncoding::LegacyAnsi;
}

std::string text_encoding_label(TextEncoding e) {
    switch (e) {
        case TextEncoding::Utf8:       return "UTF-8";
        case TextEncoding::Utf8Bom:    return "UTF-8 with BOM";
        case TextEncoding::Utf16Le:    return "UTF-16LE";
        case TextEncoding::Utf16Be:    return "UTF-16BE";
        case TextEncoding::LegacyAnsi:
#ifdef _WIN32
            return "GBK/ANSI (code page " + std::to_string(static_cast<unsigned>(::GetACP())) + ")";
#else
            return "legacy non-UTF-8";
#endif
    }
    return "UTF-8";
}

bool looks_binary_bytes(std::string_view head) noexcept {
    if (head.size() >= 4) {
        const auto b0 = static_cast<unsigned char>(head[0]);
        const auto b1 = static_cast<unsigned char>(head[1]);
        const auto b2 = static_cast<unsigned char>(head[2]);
        const auto b3 = static_cast<unsigned char>(head[3]);
        if (b0 == 0xFF && b1 == 0xFE && b2 == 0x00 && b3 == 0x00) return true;
        if (b0 == 0x00 && b1 == 0x00 && b2 == 0xFE && b3 == 0xFF) return true;
    }
    if (starts_with(head, kBomUtf16Le) || starts_with(head, kBomUtf16Be)) return false;
    if (head.find('\0') == std::string_view::npos) return false;
    return !sniff_utf16_no_bom(head).has_value();
}

std::string decode_text(std::string_view bytes, TextEncoding enc) {
    switch (enc) {
        case TextEncoding::Utf8:
            return std::string(bytes);
        case TextEncoding::Utf8Bom:
            if (starts_with(bytes, kBomUtf8)) bytes.remove_prefix(kBomUtf8.size());
            return std::string(bytes);
        case TextEncoding::Utf16Le:
            if (starts_with(bytes, kBomUtf16Le)) bytes.remove_prefix(kBomUtf16Le.size());
            return utf16_to_utf8(bytes, true);
        case TextEncoding::Utf16Be:
            if (starts_with(bytes, kBomUtf16Be)) bytes.remove_prefix(kBomUtf16Be.size());
            return utf16_to_utf8(bytes, false);
        case TextEncoding::LegacyAnsi: {
#ifdef _WIN32
            bool ok = false;
            std::string out = cp_to_utf8(bytes, CP_ACP, &ok);
            if (ok && is_valid_utf8(out)) return out;
            return sanitize_utf8(bytes);
#else
            return std::string(bytes);
#endif
        }
    }
    return std::string(bytes);
}

std::string encode_text(std::string_view utf8, TextEncoding enc, bool* lossy) {
    if (lossy) *lossy = false;
    // Never double a BOM: the caller's UTF-8 text is the body only.
    if (starts_with(utf8, kBomUtf8)) utf8.remove_prefix(kBomUtf8.size());
    switch (enc) {
        case TextEncoding::Utf8:
            return std::string(utf8);
        case TextEncoding::Utf8Bom: {
            std::string out(kBomUtf8);
            out.append(utf8);
            return out;
        }
        case TextEncoding::Utf16Le: {
            std::string out(kBomUtf16Le);
            out += utf8_to_utf16(utf8, true);
            return out;
        }
        case TextEncoding::Utf16Be: {
            std::string out(kBomUtf16Be);
            out += utf8_to_utf16(utf8, false);
            return out;
        }
        case TextEncoding::LegacyAnsi:
#ifdef _WIN32
            return utf8_to_cp(utf8, CP_ACP, lossy);
#else
            return std::string(utf8);
#endif
    }
    return std::string(utf8);
}

char32_t first_unencodable(std::string_view utf8, TextEncoding enc) noexcept {
#ifdef _WIN32
    if (enc != TextEncoding::LegacyAnsi) return 0;
    const UINT cp = ::GetACP();
    std::size_t i = 0;
    while (i < utf8.size()) {
        const auto c = static_cast<unsigned char>(utf8[i]);
        char32_t code = 0;
        std::size_t len = 1;
        if (c < 0x80)                     { code = c;        len = 1; }
        else if ((c & 0xE0) == 0xC0)      { code = c & 0x1Fu; len = 2; }
        else if ((c & 0xF0) == 0xE0)      { code = c & 0x0Fu; len = 3; }
        else if ((c & 0xF8) == 0xF0)      { code = c & 0x07u; len = 4; }
        else return 0xFFFD;
        if (i + len > utf8.size()) return 0xFFFD;
        for (std::size_t k = 1; k < len; ++k)
            code = (code << 6) | (static_cast<unsigned char>(utf8[i + k]) & 0x3Fu);
        if (code >= 0x80) {
            wchar_t w[2];
            int wlen = 1;
            if (code <= 0xFFFF) {
                w[0] = static_cast<wchar_t>(code);
            } else {
                const char32_t v = code - 0x10000;
                w[0] = static_cast<wchar_t>(0xD800 + (v >> 10));
                w[1] = static_cast<wchar_t>(0xDC00 + (v & 0x3FF));
                wlen = 2;
            }
            BOOL used_default = FALSE;
            char buf[8];
            const int n = ::WideCharToMultiByte(cp, WC_NO_BEST_FIT_CHARS, w, wlen,
                                                buf, sizeof buf, nullptr, &used_default);
            if (n <= 0 || used_default) return code;
        }
        i += len;
    }
    return 0;
#else
    (void)utf8;
    (void)enc;
    return 0;
#endif
}

std::string utf8_from_codepoint(char32_t cp) {
    std::string out;
    append_utf8(out, cp);
    return out;
}

std::optional<DecodedFile> decode_file_text(std::string_view bytes) {
    auto enc = detect_text_encoding(bytes);
    if (!enc) return std::nullopt;
    DecodedFile d;
    d.encoding = *enc;
    d.had_bom  = (*enc == TextEncoding::Utf8Bom || *enc == TextEncoding::Utf16Le
                  || *enc == TextEncoding::Utf16Be);
    d.text     = decode_text(bytes, *enc);
    d.converted = d.text.size() != bytes.size()
                  || !std::equal(d.text.begin(), d.text.end(), bytes.begin());
    return d;
}

std::string apply_windows_script_rules(std::string_view path, std::string utf8_text,
                                       ScriptRules* out) {
    ScriptRules local;
    if (is_batch_script_path(path)) {
        // cmd.exe: no BOM, CRLF, and a UTF-8 page switch before any non-ASCII.
        if (starts_with(utf8_text, kBomUtf8)) utf8_text.erase(0, kBomUtf8.size());
        std::string crlf;
        crlf.reserve(utf8_text.size() + utf8_text.size() / 20 + 24);
        for (std::size_t i = 0; i < utf8_text.size(); ++i) {
            if (utf8_text[i] == '\n' && (i == 0 || utf8_text[i - 1] != '\r'))
                crlf.push_back('\r');
            crlf.push_back(utf8_text[i]);
        }
        if (crlf != utf8_text) local.crlf_normalized = true;
        if (has_non_ascii(crlf) && !batch_sets_codepage(crlf)) {
            crlf.insert(0, "@chcp 65001>nul\r\n");
            local.chcp_added = true;
        }
        if (out) *out = local;
        return crlf;
    }
    if (is_powershell_script_path(path)) {
        if (starts_with(utf8_text, kBomUtf8)) utf8_text.erase(0, kBomUtf8.size());
        if (has_non_ascii(utf8_text)) local.ps1_needs_bom = true;
        if (out) *out = local;
        return utf8_text;
    }
    if (out) *out = local;
    return utf8_text;
}

} // namespace mcp::tools::util

// SPDX-License-Identifier: Apache-2.0
#include <mcp/tools/util/utf8.hpp>

#include <algorithm>
#include <cstdint>
#include <cstring>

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

bool is_valid_utf8(std::string_view s) noexcept {
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        // ASCII fast path, 8 bytes at a time: source files are almost all
        // ASCII, and this runs over every byte of every read/edit/write.
        while (i + 8 <= n) {
            std::uint64_t w;
            std::memcpy(&w, s.data() + i, 8);
            if (w & 0x8080808080808080ull) break;
            i += 8;
        }
        if (i >= n) break;
        unsigned char c = (unsigned char)s[i];
        if (c < 0x80) { ++i; continue; }
        int extra; unsigned char mask; uint32_t min_cp;
        if      ((c & 0xE0) == 0xC0) { extra = 1; mask = 0x1F; min_cp = 0x80; }
        else if ((c & 0xF0) == 0xE0) { extra = 2; mask = 0x0F; min_cp = 0x800; }
        else if ((c & 0xF8) == 0xF0) { extra = 3; mask = 0x07; min_cp = 0x10000; }
        else return false;
        if (i + (size_t)extra >= n) return false;   // last continuation byte is s[i+extra]
        uint32_t cp = c & mask;
        for (int k = 1; k <= extra; ++k) {
            unsigned char d = (unsigned char)s[i + (size_t)k];
            if ((d & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (d & 0x3F);
        }
        if (cp < min_cp || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        i += (size_t)extra + 1;
    }
    return true;
}

std::string sanitize_utf8(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    auto repl = [&]{ out.append("\xEF\xBF\xBD"); };
    size_t i = 0;
    while (i < in.size()) {
        unsigned char c = (unsigned char)in[i];
        if (c < 0x80) { out.push_back((char)c); ++i; continue; }
        int extra; unsigned char mask; uint32_t min_cp;
        if      ((c & 0xE0) == 0xC0) { extra = 1; mask = 0x1F; min_cp = 0x80; }
        else if ((c & 0xF0) == 0xE0) { extra = 2; mask = 0x0F; min_cp = 0x800; }
        else if ((c & 0xF8) == 0xF0) { extra = 3; mask = 0x07; min_cp = 0x10000; }
        else { repl(); ++i; continue; }
        if (i + (size_t)extra >= in.size()) { repl(); ++i; continue; }
        uint32_t cp = c & mask;
        bool ok = true;
        for (int k = 1; k <= extra; ++k) {
            unsigned char d = (unsigned char)in[i + (size_t)k];
            if ((d & 0xC0) != 0x80) { ok = false; break; }
            cp = (cp << 6) | (d & 0x3F);
        }
        if (!ok || cp < min_cp || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            repl(); ++i; continue;
        }
        out.append(in.data() + i, (size_t)(extra + 1));
        i += (size_t)extra + 1;
    }
    return out;
}

#ifdef _WIN32
static std::string windows_cp_to_utf8(std::string_view s, UINT cp) {
    if (s.empty()) return {};
    int wlen = ::MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), nullptr, 0);
    if (wlen <= 0) return {};
    std::wstring w((size_t)wlen, L'\0');
    ::MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), w.data(), wlen);
    int u8 = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), wlen, nullptr, 0, nullptr, nullptr);
    if (u8 <= 0) return {};
    std::string out((size_t)u8, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.data(), wlen, out.data(), u8, nullptr, nullptr);
    return out;
}
#endif

std::size_t safe_utf8_cut(std::string_view s, std::size_t max_bytes) noexcept {
    if (s.size() <= max_bytes) return s.size();
    std::size_t cut = max_bytes;
    while (cut > 0 && cut < s.size() && ((unsigned char)s[cut] & 0xC0) == 0x80)
        --cut;
    return cut;
}

namespace {

// Length of the incomplete UTF-8 sequence that ends `s` (0 = none): a lead
// byte plus fewer continuation bytes than its width. A capture cut at a byte
// cap ends exactly like this; trimming it keeps the last line from falling
// into the per-line code-page fallback below, which would re-decode the WHOLE
// line as GBK and turn its Chinese into mojibake. Same rule as jx-assistant's
// trimIncompleteUTF8Tail: only act when what remains is valid UTF-8.
std::size_t incomplete_utf8_tail(std::string_view s) noexcept {
    std::size_t i = s.size();
    std::size_t cont = 0;
    while (i > 0 && cont < 3 && (static_cast<unsigned char>(s[i - 1]) & 0xC0) == 0x80) {
        --i;
        ++cont;
    }
    if (i == 0) return 0;
    const unsigned char lead = static_cast<unsigned char>(s[i - 1]);
    std::size_t need = 0;
    if ((lead & 0xE0) == 0xC0)      need = 2;
    else if ((lead & 0xF0) == 0xE0) need = 3;
    else if ((lead & 0xF8) == 0xF0) need = 4;
    else return 0;
    const std::size_t have = s.size() - (i - 1);
    return have < need ? have : 0;
}

} // namespace

std::string to_valid_utf8(std::string s) {
    if (is_valid_utf8(s)) return s;
    // A byte-capped capture ends mid-character: drop the incomplete tail when
    // that leaves valid UTF-8, BEFORE any code-page fallback sees the bytes.
    if (const std::size_t cut = incomplete_utf8_tail(s); cut != 0
        && is_valid_utf8(std::string_view{s}.substr(0, s.size() - cut)))
        s.resize(s.size() - cut);
    if (is_valid_utf8(s)) return s;
#ifdef _WIN32
    // Per-line retry, not per-capture: mixed output is normal on Chinese
    // Windows (a UTF-8 file and a GBK file read in one command, cmd's OEM
    // error text after a UTF-8 echo). One code page for the whole block
    // corrupts the part that was already correct. Must stay in sync with
    // xibe's src/tool/util/utf8.cpp.
    const UINT console_cp = ::GetConsoleOutputCP();
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const std::size_t nl  = s.find('\n', i);
        const std::size_t end = (nl == std::string::npos) ? s.size() : nl + 1;
        std::string_view line{s.data() + i, end - i};
        // The final line of a mixed capture can carry the same cut tail; the
        // whole-buffer check above only fires when everything else was valid.
        if (end == s.size() && !is_valid_utf8(line)) {
            if (const std::size_t cut = incomplete_utf8_tail(line);
                cut != 0 && is_valid_utf8(line.substr(0, line.size() - cut)))
                line.remove_suffix(cut);
        }
        if (is_valid_utf8(line)) {
            out.append(line);
        } else {
            std::string converted;
            if (console_cp != 0 && console_cp != CP_UTF8)
                converted = windows_cp_to_utf8(line, console_cp);
            if (converted.empty() || !is_valid_utf8(converted))
                converted = windows_cp_to_utf8(line, CP_ACP);
            if (!converted.empty() && is_valid_utf8(converted))
                out += converted;
            else
                out += sanitize_utf8(line);
        }
        i = end;
    }
    return out;
#else
    return sanitize_utf8(s);
#endif
}

bool looks_mojibake(std::string_view s) noexcept {
    if (s.find("\xEF\xBF\xBD") != std::string_view::npos) return true;   // U+FFFD
    // Every character in the sample is a 3-byte CJK ideograph (see the
    // header); two hits out of 24 is the same threshold jx-assistant ships —
    // one stray character in a quotation is not enough to flag.
    static constexpr std::string_view kSample =
        "\xE9\x8A\x86\xE9\x94\x9B\xE9\x88\xA5\xE9\x8D\x9C\xE9\x96\xBF\xE9\x91\xB4\xE5\xA8\xB4\xE9\x8F\x82"
        "\xE7\xBB\x8B\xE7\xBC\x82\xE9\x8D\x90\xE9\x91\xBB\xE9\x8F\x88\xE5\xAE\xB8\xE7\x92\x81\xE9\x8F\x84"
        "\xE9\x8D\x9A\xE7\x80\xB9\xE9\x8E\xB4\xE7\xBC\x81\xE9\x8D\x92\xE9\x8F\x83\xE9\x8D\x99\xE9\x94\x9F";
    int hits = 0;
    for (std::size_t i = 0; i + 3 <= kSample.size(); i += 3)
        if (s.find(kSample.substr(i, 3)) != std::string_view::npos && ++hits >= 2)
            return true;
    return false;
}

std::string clip_line(std::string_view line, std::size_t focus, std::size_t max_bytes) {
    if (line.size() <= max_bytes) return std::string{line};
    const auto back_to_char = [&](std::size_t i) {
        while (i > 0 && i < line.size()
               && (static_cast<unsigned char>(line[i]) & 0xC0) == 0x80) --i;
        return i;
    };
    std::size_t start = focus > max_bytes / 4 ? focus - max_bytes / 4 : 0;
    if (start + max_bytes > line.size()) start = line.size() - max_bytes;
    start = back_to_char(start);
    const std::size_t end = back_to_char(std::min(line.size(), start + max_bytes));
    std::string out;
    if (start > 0) out += "[" + std::to_string(start) + " bytes] \xe2\x80\xa6";
    out.append(line.substr(start, end - start));
    if (end < line.size())
        out += "\xe2\x80\xa6 [" + std::to_string(line.size() - end) + " bytes]";
    return out;
}

std::string strip_terminal_controls(std::string_view in) {
    // Nothing to strip is the overwhelmingly common case (rg --json, git,
    // compilers with NO_COLOR): one tight scan, then return a plain copy.
    auto is_plain = [](unsigned char c) noexcept {
        return (c >= 0x20 && c != 0x7f) || c == '\t' || c == '\n';
    };
    {
        std::size_t k = 0;
        while (k < in.size() && is_plain(static_cast<unsigned char>(in[k]))) ++k;
        if (k == in.size()) return std::string{in};
    }
    std::string out;
    out.reserve(in.size());
    // Byte offset in `out` where the CURRENT (unterminated) line starts.
    // \r rewinds to it; \n advances it past the newline just written.
    std::size_t line_start = 0;

    for (std::size_t i = 0; i < in.size(); ) {
        const unsigned char b = static_cast<unsigned char>(in[i]);

        // Fast path: append the whole run of plain bytes (anything that is
        // not ESC / CR / BS / other C0 / DEL) in one go. `\n` is plain but
        // moves line_start, so it ends a run and is handled below.
        if (b >= 0x20 && b != 0x7f) {
            std::size_t j = i + 1;
            while (j < in.size()) {
                const unsigned char c = static_cast<unsigned char>(in[j]);
                if (c < 0x20 || c == 0x7f) break;
                ++j;
            }
            out.append(in.data() + i, j - i);
            i = j;
            continue;
        }

        if (b == 0x1b) {                               // ESC — classify
            if (i + 1 >= in.size()) break;             // dangling ESC at end: drop
            const unsigned char next = static_cast<unsigned char>(in[i + 1]);
            if (next == '[') {                         // CSI … final 0x40–0x7E
                std::size_t j = i + 2;
                bool complete = false;
                while (j < in.size()) {
                    const unsigned char c = static_cast<unsigned char>(in[j++]);
                    if (c >= 0x40 && c <= 0x7e) { complete = true; break; }
                }
                if (!complete) break;                  // cut mid-CSI: drop tail
                i = j;
                continue;
            }
            if (next == ']' || next == 'P' || next == '^'
                || next == '_' || next == 'X') {       // OSC/DCS/PM/APC/SOS
                std::size_t j = i + 2;
                bool complete = false;
                // Cap the scan so a garbage buffer full of binary can't
                // make one unterminated OSC swallow megabytes.
                const std::size_t cap = std::min(in.size(), j + 8192);
                while (j < cap) {
                    const unsigned char c = static_cast<unsigned char>(in[j]);
                    if (c == 0x07) { ++j; complete = true; break; }
                    if (c == 0x1b && j + 1 < in.size() && in[j + 1] == '\\') {
                        j += 2; complete = true; break;
                    }
                    ++j;
                }
                if (!complete && j >= in.size()) break; // cut mid-string: drop tail
                i = j;                                  // complete, or cap hit
                continue;
            }
            i += 2;                                    // two-byte ESC pair
            continue;
        }

        if (b == '\r') {                               // CR: overwrite semantics
            if (i + 1 < in.size() && in[i + 1] == '\n') {
                out.push_back('\n');                   // \r\n → \n
                line_start = out.size();
                i += 2;
                continue;
            }
            if (i + 1 >= in.size()) { ++i; continue; } // trailing \r: no-op
            out.resize(line_start);                    // progress-bar rewind
            ++i;
            continue;
        }

        if (b == '\n') {
            out.push_back('\n');
            line_start = out.size();
            ++i;
            continue;
        }

        if (b == '\b') {                               // BS: erase prev codepoint
            std::size_t p = out.size();
            while (p > line_start
                   && (static_cast<unsigned char>(out[p - 1]) & 0xC0) == 0x80)
                --p;                                   // skip continuations
            if (p > line_start) --p;                   // the lead / ASCII byte
            out.resize(p);
            ++i;
            continue;
        }

        if (b < 0x20 && b != '\t') { ++i; continue; }  // other C0: drop
        if (b == 0x7f) { ++i; continue; }              // DEL: drop

        out.push_back(in[i]);
        ++i;
    }
    return out;
}

} // namespace mcp::tools::util

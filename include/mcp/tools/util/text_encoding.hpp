// SPDX-License-Identifier: Apache-2.0
#pragma once
// Text-file encodings the agent tools can read, edit and write without
// corrupting them: UTF-8 (with or without BOM), UTF-16LE/BE (BOM, or the
// NUL-lane heuristic for BOM-less ASCII), and the Windows legacy ANSI code
// page (CP936 / GBK on Chinese Windows, CP1252 on Western ones).
//
// Tools keep non-UTF-8 files in their own encoding: they decode to UTF-8 for
// matching/viewing and re-encode on write, so a GBK .cmd or a UTF-16 log
// stays readable by the program that owns it.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace mcp::tools::util {

enum class TextEncoding : std::uint8_t {
    Utf8,        // no BOM
    Utf8Bom,     // EF BB BF + UTF-8
    Utf16Le,     // FF FE + UTF-16LE (BOM-less tolerated when the NUL lanes say so)
    Utf16Be,     // FE FF + UTF-16BE
    LegacyAnsi,  // not valid UTF-8: system ANSI code page (GBK/CP936 here)
};

// Classify raw file bytes. nullopt = binary (NUL bytes that are not UTF-16,
// or a UTF-32 BOM).
[[nodiscard]] std::optional<TextEncoding> detect_text_encoding(std::string_view bytes) noexcept;

// Human-readable encoding name for notes/errors: "UTF-8", "UTF-8 with BOM",
// "UTF-16LE", "UTF-16BE", "GBK/ANSI (code page 936)".
[[nodiscard]] std::string text_encoding_label(TextEncoding e);

// True when a leading chunk of a file is binary for tool purposes: it holds
// NUL bytes and is not UTF-16 text. Replaces the bare `memchr('\0')` check,
// which misclassified every UTF-16 file as binary.
[[nodiscard]] bool looks_binary_bytes(std::string_view head) noexcept;

// Decode to UTF-8 (BOM stripped). For LegacyAnsi this transcodes from the
// Windows ANSI code page; unrepresentable bytes fall back to U+FFFD. Never
// returns invalid UTF-8 on Windows; on other platforms LegacyAnsi is passed
// through (the output layer sanitises it).
[[nodiscard]] std::string decode_text(std::string_view bytes, TextEncoding enc);

// Encode UTF-8 back to `enc`, BOM included for Utf8Bom/Utf16*. `*lossy` is set
// when a character had no representation in the target code page (LegacyAnsi
// only) — callers then keep the text UTF-8 instead of writing '?' bytes.
[[nodiscard]] std::string encode_text(std::string_view utf8, TextEncoding enc,
                                      bool* lossy = nullptr);

// The first code point in `utf8` that `enc` cannot represent (0 = all of it
// fits). edit / apply_patch refuse the write when this is non-zero instead of
// letting WideCharToMultiByte substitute '?' — one substitution and the
// character is gone for good. (jx-assistant's rule, ported.)
[[nodiscard]] char32_t first_unencodable(std::string_view utf8, TextEncoding enc) noexcept;

// One code point as UTF-8, for diagnostics that name the offending character.
[[nodiscard]] std::string utf8_from_codepoint(char32_t cp);

struct DecodedFile {
    std::string   text;       // UTF-8, BOM stripped
    TextEncoding  encoding = TextEncoding::Utf8;
    bool          had_bom  = false;
    bool          converted = false;  // text differs from the original bytes
};

// detect + decode in one step; nullopt when the bytes are binary.
[[nodiscard]] std::optional<DecodedFile> decode_file_text(std::string_view bytes);

// ── Windows script conventions ──────────────────────────────────────────────
// Windows PowerShell 5.1 reads a UTF-8 script WITHOUT a BOM as the ANSI code
// page (GBK) — Chinese .ps1 files break. cmd.exe cannot parse a batch file
// with LF-only line endings, cannot survive a UTF-8 BOM, and reads UTF-8
// Chinese under the console code page unless the script switches it first.
// The write / apply_patch tools run new UTF-8 script text through this so a
// model-written script works on the first try.
struct ScriptRules {
    bool ps1_needs_bom   = false;  // .ps1/.psm1/.psd1 with non-ASCII → UTF-8 BOM
    bool chcp_added      = false;  // prepended @chcp 65001>nul (UTF-8 batch)
    bool crlf_normalized = false;  // LF → CRLF for .cmd/.bat
};
[[nodiscard]] std::string apply_windows_script_rules(std::string_view path,
                                                     std::string utf8_text,
                                                     ScriptRules* out = nullptr);
[[nodiscard]] bool is_powershell_script_path(std::string_view path) noexcept;
[[nodiscard]] bool is_batch_script_path(std::string_view path) noexcept;

} // namespace mcp::tools::util

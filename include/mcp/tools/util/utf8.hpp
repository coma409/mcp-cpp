// SPDX-License-Identifier: Apache-2.0
#pragma once
// UTF-8 validation + repair. Subprocess output on Windows is whatever code
// page cmd.exe/PowerShell picked (usually OEM/CP1252), but nlohmann::json
// throws type_error.316 on any non-UTF-8 byte. Every string we hand the API
// must pass through to_valid_utf8 at the capture boundary.

#include <string>
#include <string_view>

namespace mcp::tools::util {

[[nodiscard]] bool is_valid_utf8(std::string_view s) noexcept;
[[nodiscard]] std::string sanitize_utf8(std::string_view s);
// Valid UTF-8 out of whatever a child wrote. A capture cut at a byte cap can
// end mid-character: the incomplete tail is dropped (when the rest is valid
// UTF-8) before the per-line code-page fallback, so a truncated Chinese line
// is not re-decoded as GBK.
[[nodiscard]] std::string to_valid_utf8(std::string s);
[[nodiscard]] std::size_t safe_utf8_cut(std::string_view s, std::size_t max_bytes) noexcept;

// True when `s` reads as mojibake: it holds U+FFFD, or two or more of the
// high-frequency characters a UTF-8 -> GBK mis-decode produces ("涓枃" for
// "中文"). A mis-decode is itself valid UTF-8, so to_valid_utf8 cannot see
// it; the shell tool uses this to warn the model instead of letting it build
// on garbled text.
[[nodiscard]] bool looks_mojibake(std::string_view s) noexcept;

// Apply terminal line-discipline to captured subprocess output so raw
// control bytes can never reach a UI cell grid or the model:
//   • ESC sequences are consumed whole — CSI through its final byte
//     (0x40–0x7E), OSC/DCS/SOS/PM/APC through BEL or ST, two-byte ESC+X
//     pairs. A sequence left INCOMPLETE at the end of the buffer (a
//     progress snapshot can cut mid-CSI) is dropped, not passed through
//     as literal parameter bytes — "\x1b[1;24" must not surface as
//     "[1;24" (or, ESC-swallowed, as a stray "r" once the final byte
//     arrives in the next snapshot).
//   • lone \r applies OVERWRITE semantics: the current output line is
//     erased back to its start, exactly what a terminal does with
//     progress bars ("12%\r13%\r…\r100%" collapses to "100%").
//     \r\n normalises to \n.
//   • \b erases the previous codepoint on the current line.
//   • every other C0 byte and DEL is dropped; \n and \t are kept.
// UTF-8 is passed through untouched (the function is byte-transparent
// outside control sequences); run to_valid_utf8 after this for the
// encoding guarantee.
[[nodiscard]] std::string strip_terminal_controls(std::string_view in);

// A line longer than max_bytes, cut to a window around byte `focus` on UTF-8
// boundaries, with the dropped byte counts noted at each end. Keeps one match
// in a minified file from dumping megabytes into a search result.
inline constexpr std::size_t kMaxShownLineBytes = 500;
[[nodiscard]] std::string clip_line(std::string_view line, std::size_t focus = 0,
                                    std::size_t max_bytes = kMaxShownLineBytes);

} // namespace mcp::tools::util

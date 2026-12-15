// SPDX-License-Identifier: Apache-2.0
//
// outline.hpp — a source file's shape, from its text alone: the definition
// lines (functions, classes, headings) and the line range of one symbol.
// Shared by `read` (auto outline for big files, symbol=) and `outline`.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mcp::tools::detail::outline {

// Flat outline of a big file: "L12: void foo()" per definition.
[[nodiscard]] std::string render(std::string_view content);

// Nested outline: one row per definition / heading, indented by its
// leading-whitespace depth, as `L<start>-<end>: <signature>` (`L<n>:` when
// the end can't be told or equals the start). The end comes from
//   - brace matching (C-family, JS/TS, Rust, Go, Java, C#, ...),
//   - the indented body after a `:` (Python and other indent languages),
//   - the next heading of the same or a higher level (Markdown, chosen by
//     `path`'s extension: .md / .markdown / .mdx).
// `total_defs` gets the count before the max_entries cut.
[[nodiscard]] std::string render_nested(std::string_view content,
                                        std::size_t max_entries, int& total_defs,
                                        std::string_view path = {});

// The 1-based last line of the block a definition on `def_line` opens, via
// brace matching or (after a trailing `:`) indentation; scans at most
// `max_span` lines. `*closed` reports whether the end was really found.
[[nodiscard]] int block_end(const std::vector<std::string_view>& lines, int def_line,
                            int max_span, bool* closed = nullptr);

// The 1-based [start, end] lines of `symbol`'s definition and body. Sets
// *decl_only when only a declaration (no body) was found.
[[nodiscard]] std::optional<std::pair<int, int>>
symbol_range(std::string_view content, std::string_view symbol, bool* decl_only = nullptr);

}  // namespace mcp::tools::detail::outline

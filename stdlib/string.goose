// Practical byte-string helpers (docs/stdlib.md). Search and trim return
// slices of the input; replace is the one call that builds a fresh string.

namespace string;

import std;

// True when s has no bytes. Whitespace does not count as empty.
fn is_empty(s: const u8[:]) -> bool { s.len == 0 }

// True when s is empty or every byte is ASCII whitespace: the same set
// trim removes (space, tab, CR, LF, VT, FF).
fn is_blank(s: const u8[:]) -> bool {
    for c in s { if !is_space(c) { return false; } }
    return true;
}

// s without leading and trailing ASCII whitespace: a sub-slice, no copy.
fn trim(s: const u8[:]) -> const u8[:] {
    var i = 0;
    var e = s.len;
    while i < e && is_space(s[i]) { i += 1; }
    while e > i && is_space(s[e - 1]) { e -= 1; }
    return s[i..e];
}

// True when prefix is a leading byte sequence of s. An empty prefix matches.
fn starts_with(s: const u8[:], prefix: const u8[:]) -> bool {
    prefix.len <= s.len && s[..prefix.len] == prefix
}

// True when suffix is a trailing byte sequence of s. An empty suffix matches.
fn ends_with(s: const u8[:], suffix: const u8[:]) -> bool {
    suffix.len <= s.len && s[s.len - suffix.len..] == suffix
}

// True when needle occurs in s. An empty needle occurs at the start, as
// find reports it.
fn contains(s: const u8[:], needle: const u8[:]) -> bool { find(s, needle) >= 0 }

// s with every non-overlapping occurrence of `from` replaced by `to`,
// matched from the left. The bytes just written are not searched again.
// An empty `from` copies s, as format_replaced does: a zero-width match
// would not move the search forward.
fn replace(s: const u8[:], from: const u8[:], to: const u8[:]) -> u8[>..] {
    var out: u8[>..] = [];
    format_replaced(out, s, from, to);
    return out;
}

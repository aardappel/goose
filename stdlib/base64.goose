// Base64 and unpadded base64url (RFC 4648 §§4–5; docs/stdlib.md).
//
// The encoder and portable decoder compute the alphabet by range, so the C
// compiler can vectorize their arithmetic. Long standard-base64 decode bodies
// use runtime_ext.h's dispatched AVX2 shuffle path; other inputs keep the
// Goose decoder. All four public functions are `simd fn`s (spec §7.12).

namespace base64;

import std;

// A negative result means this C runtime has no safe AVX2 path for this input.
// Zero means an invalid body; one means it was decoded into `dst`.
extern fn decode_avx2(dst: u8[:], src: const u8[:]) -> i64 = "gs_base64_decode_avx2";

// What `value` gives for a byte outside the alphabet.
let INVALID: u8 = 255;

// The character of a 6-bit value (RFC 4648, table 1): an offset added to
// it, chosen by range. Unsigned arithmetic wraps, so negative offsets
// are written modulo 256.
fn symbol(b: u8, url: bool = false) -> u8 {
    var d: u8 = 'A';
    if b >= 26 { d = 'a' - 26; }
    if b >= 52 { d = 252; }             // '0' - 52
    if b == 62 { d = if url { 239 } else { 237 }; }   // '-' or '+' minus 62
    if b == 63 { d = if url { 32 } else { 240 }; }    // '_' or '/' minus 63
    return b + d;
}

// The 6-bit value of a character, INVALID for anything else. A range test
// is one wrapping subtraction and compare.
fn value(c: u8, url: bool = false) -> u8 {
    var v = INVALID;
    if c - 'A' < 26 { v = c - 'A'; }
    if c - 'a' < 26 { v = c - 'a' + 26; }
    if c - '0' < 10 { v = c - '0' + 52; }
    if c == (if url { '-' } else { '+' }) { v = 62; }
    if c == (if url { '_' } else { '/' }) { v = 63; }
    return v;
}

// Appends the text of `src` to `out`: four characters for every three bytes,
// the last group padded with '='.
simd fn encode(out: u8[>..]&, src: const u8[:]) {
    encode_impl(out, src, false);
}

// The URL and filename alphabet (RFC 4648 §5), without padding.
simd fn encode_url(out: u8[>..]&, src: const u8[:]) {
    encode_impl(out, src, true);
}

// Inline into each simd function so its alphabet is fixed throughout the loop.
inline fn encode_impl(out: u8[>..]&, src: const u8[:], url: bool) {
    let start = out.len;
    let rem = src.len % 3;
    let tail = if rem == 0 { 0 } else if url { rem + 1 } else { 4 };
    out.resize(start + src.len / 3 * 4 + tail, 0);
    let dst = out[start..];
    var s = src;
    var d = dst;
    // d always has room for the rest of s; testing it as well lets the
    // compiler see that every store is in bounds.
    while s.len >= 3 && d.len >= 4 {
        d[0] = symbol(s[0] >> 2, url);
        d[1] = symbol((s[0] & 3) << 4 | s[1] >> 4, url);
        d[2] = symbol((s[1] & 15) << 2 | s[2] >> 6, url);
        d[3] = symbol(s[2] & 63, url);
        s = s[3..];
        d = d[4..];
    }
    if s.len > 0 && d.len >= 2 {
        let s1: u8 = if s.len == 2 { s[1] } else { 0 };
        d[0] = symbol(s[0] >> 2, url);
        d[1] = symbol((s[0] & 3) << 4 | s1 >> 4, url);
        if d.len >= 3 { d[2] = if s.len == 2 { symbol((s1 & 15) << 2, url) } else { '=' }; }
        if d.len >= 4 { d[3] = '='; }
    }
}

// Appends the bytes `src` encodes to `out`, and returns whether `src` is
// valid base64: whole groups of four alphabet characters, the last of which
// may end in one or two '='. Invalid input leaves `out` as it was.
simd fn decode(out: u8[>..]&, src: const u8[:]) -> bool {
    if src.len % 4 != 0 { return false; }
    var padding = 0;
    if src.len > 0 && src[src.len - 1] == '=' {
        padding = if src[src.len - 2] == '=' { 2 } else { 1 };
    }
    let body = src[..src.len - (if padding > 0 { 4 } else { 0 })];
    return decode_impl(out, body, src[body.len..src.len - padding], false);
}

// Require canonical, unpadded base64url, including zero unused bits.
simd fn decode_url(out: u8[>..]&, src: const u8[:]) -> bool {
    let rem = src.len % 4;
    if rem == 1 { return false; }
    let end = src.len - rem;
    return decode_impl(out, src[..end], src[end..], true);
}

// The tail has zero, two or three alphabet characters, excluding padding.
inline fn decode_impl(out: u8[>..]&, body: const u8[:], tail: const u8[:], url: bool) -> bool {
    let start = out.len;
    out.resize(start + body.len / 4 * 3 + (if tail.len > 0 { tail.len - 1 } else { 0 }), 0);
    let dst = out[start..];
    var s = body;
    var o = dst;
    // The fallback accumulates validity rather than testing per group, which
    // keeps its loop free of exits: values fit in six bits, so only INVALID
    // among them ORs to INVALID.
    var seen: u8  = 0;
    var fast: i64 = -1;
    if !url && body.len >= 32 {
        fast = decode_avx2(o[..body.len / 4 * 3], body);
        if fast == 0 {
            out.resize(start);
            return false;
        }
    }
    if fast > 0 {
        let decoded = body.len / 4 * 3;
        s = body[body.len..];
        o = dst[decoded..];
    } else {
        while s.len >= 4 && o.len >= 3 {
            let a = value(s[0], url);
            let b = value(s[1], url);
            let c = value(s[2], url);
            let d = value(s[3], url);
            seen |= a | b | c | d;
            o[0] = a << 2 | b >> 4;
            o[1] = b << 4 | c >> 2;
            o[2] = c << 6 | d;
            s = s[4..];
            o = o[3..];
        }
    }
    var valid = fast > 0 || seen != INVALID;
    if valid && tail.len >= 2 {
        let a = value(tail[0], url);
        let b = value(tail[1], url);
        let c = if tail.len == 3 { value(tail[2], url) } else { 0 };
        let unused = if tail.len == 2 { b & 15 } else { c & 3 };
        if (a | b | c) == INVALID || (url && unused != 0) {
            valid = false;
        } else if o.len >= 1 {
            o[0] = a << 2 | b >> 4;
            if tail.len == 3 && o.len >= 2 { o[1] = b << 4 | c >> 2; }
        }
    }
    if !valid { out.resize(start); }
    return valid;
}

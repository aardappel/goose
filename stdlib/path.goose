// Lexical path operations over UTF-8 byte slices (docs/stdlib.md).
//
// Both `/` and `\` are treated as separators on every platform, recognizing
// POSIX roots (`/`), Windows drive prefixes (`C:`, `C:/`, `C:\`), and UNC
// roots (`//server/share`, `\\server\share`). Inspection functions return
// slices into the input without copying; `clean`, `join` and `with_ext`
// append normalized output to a caller-provided `u8[>..]&` builder.

namespace path;

import std;

fn path_detail::is_sep(c: u8) -> bool {
    return c == '/' || c == '\\';
}

// Length of a UNC root (`//server/share` or `\\server\share`) at the start of
// `p`, or 0 when `p` does not begin with a valid server and share name.
fn path_detail::unc_root_len(p: const u8[:]) -> i64 {
    if p.len < 5 || !is_sep(p[0]) || !is_sep(p[1]) || is_sep(p[2]) { return 0; }
    var server_end = 2;
    while server_end < p.len && !is_sep(p[server_end]) { server_end++; }
    if server_end + 1 >= p.len || is_sep(p[server_end + 1]) { return 0; }
    var share_end = server_end + 1;
    while share_end < p.len && !is_sep(p[share_end]) { share_end++; }
    return share_end;
}

// Byte length of `p`'s root or drive prefix:
//   - Windows drive absolute `C:/` or `C:\`: 3
//   - Windows drive relative `C:`: 2
//   - UNC root `//server/share` or `\\server\share`: end of share
//   - POSIX root `/` or `\`: 1
//   - Relative path: 0
fn path_detail::root_len(p: const u8[:]) -> i64 {
    if p.len >= 2 && ascii::is_alpha(p[0]) && p[1] == ':' {
        if p.len >= 3 && is_sep(p[2]) { return 3; }
        return 2;
    }
    let unc = unc_root_len(p);
    if unc > 0 { return unc; }
    if p.len >= 1 && is_sep(p[0]) { return 1; }
    return 0;
}

// Byte offset of the extension's leading `.` inside a base name `b`, or
// `b.len` when `b` has no extension. The extension starts at the last `.`
// preceded by at least one non-`.` byte, so `.`, `..`, `.gitignore` and
// `..hidden` have no extension.
fn path_detail::ext_offset(b: const u8[:]) -> i64 {
    var i = b.len;
    while i > 0 {
        i--;
        if b[i] == '.' {
            var j = i;
            while j > 0 {
                j--;
                if b[j] != '.' { return i; }
            }
            return b.len;
        }
    }
    return b.len;
}

// Whether `p` is rooted (independent of a working directory): POSIX `/`,
// UNC `//server/share` / `\\server\share`, or Windows drive `C:/` / `C:\`.
// Drive-relative paths such as `C:` and `C:foo` are not absolute.
fn is_abs(p: const u8[:]) -> bool {
    if p.len >= 1 && path_detail::is_sep(p[0]) { return true; }
    return p.len >= 3 && ascii::is_alpha(p[0]) && p[1] == ':' && path_detail::is_sep(p[2]);
}

// The root or drive prefix of `p`, as a slice into `p`, or empty for a plain
// relative path.
fn root(p: const u8[:]) -> const u8[:] {
    return p[..path_detail::root_len(p)];
}

// Splits `p` into `(dir, base)` as slices into `p`, stripping trailing
// separators outside the root. A root-only or empty path yields `(root, "")`;
// a single relative name yields `("", name)`.
fn split(p: const u8[:]) -> const u8[:], const u8[:] {
    let r = path_detail::root_len(p);
    var end = p.len;
    while end > r && path_detail::is_sep(p[end - 1]) { end--; }
    if end == r { return p[..r], p[end..end]; }
    var sep = end;
    while sep > r && !path_detail::is_sep(p[sep - 1]) { sep--; }
    if sep == r { return p[..r], p[r..end]; }
    var dir_end = sep;
    while dir_end > r && path_detail::is_sep(p[dir_end - 1]) { dir_end--; }
    return p[..dir_end], p[sep..end];
}

// The directory portion of `p`, equal to the first result of `split(p)`.
fn dir(p: const u8[:]) -> const u8[:] {
    let d, _ = split(p);
    return d;
}

// The final component of `p`, equal to the second result of `split(p)`.
fn base(p: const u8[:]) -> const u8[:] {
    let _, b = split(p);
    return b;
}

// The extension of `p`'s final component, including its leading `.`, or empty
// when there is none. Dotfiles such as `.gitignore` have an empty extension;
// multi-dot names such as `archive.tar.gz` yield `.gz`.
fn ext(p: const u8[:]) -> const u8[:] {
    let b = base(p);
    return b[path_detail::ext_offset(b)..];
}

// `p`'s final component without its extension, so `stem(p)` followed by
// `ext(p)` equals `base(p)`.
fn stem(p: const u8[:]) -> const u8[:] {
    let b = base(p);
    return b[..path_detail::ext_offset(b)];
}

// F(part) for each lexical component of `p`, as slices into `p`. Yields
// `root(p)` first when non-empty, then each non-empty segment between
// separators, keeping `.` and `..` as written.
fn each_part<F>(p: const u8[:]) {
    let r = path_detail::root_len(p);
    if r > 0 { F(p[..r]); }
    var pos = r;
    while pos < p.len {
        while pos < p.len && path_detail::is_sep(p[pos]) { pos++; }
        let start = pos;
        while pos < p.len && !path_detail::is_sep(p[pos]) { pos++; }
        if pos > start { F(p[start..pos]); }
    }
}

// Root kinds accumulated by `clean` and `join`:
//   0 = relative, 1 = POSIX `/`, 2 = drive-relative `X:`,
//   3 = drive-absolute `X:/`, 4 = UNC `//server/share`.
let path_detail::ROOT_REL: i64 = 0;
let path_detail::ROOT_POSIX: i64 = 1;
let path_detail::ROOT_DRIVE_REL: i64 = 2;
let path_detail::ROOT_DRIVE_ABS: i64 = 3;
let path_detail::ROOT_UNC: i64 = 4;

struct path_detail::State {
    root_kind:  i64         = 0,
    drive:      u8          = 0,
    unc_server: const u8[:] = "",
    unc_share:  const u8[:] = "",
}

// Feed one path into the lexical accumulator (`s`, `segs`). A path with a
// root or drive prefix replaces everything accumulated before it.
inline fn path_detail::push_path(s: State&, segs: (const u8[:])[>..]&, p: const u8[:]) {
    if p.len == 0 { return; }
    var pos = 0;
    if p.len >= 2 && ascii::is_alpha(p[0]) && p[1] == ':' {
        s.drive = p[0];
        segs.clear();
        if p.len >= 3 && is_sep(p[2]) {
            s.root_kind = ROOT_DRIVE_ABS;
            pos = 3;
        } else {
            s.root_kind = ROOT_DRIVE_REL;
            pos = 2;
        }
    } else if is_sep(p[0]) {
        segs.clear();
        let unc = unc_root_len(p);
        if unc > 0 {
            var server_end = 2;
            while server_end < unc && !is_sep(p[server_end]) { server_end++; }
            s.root_kind = ROOT_UNC;
            s.unc_server = p[2..server_end];
            s.unc_share = p[server_end + 1..unc];
            pos = unc;
        } else {
            s.root_kind = ROOT_POSIX;
            pos = 1;
        }
    }
    let rooted = s.root_kind == ROOT_POSIX || s.root_kind == ROOT_DRIVE_ABS ||
                 s.root_kind == ROOT_UNC;
    while pos < p.len {
        while pos < p.len && is_sep(p[pos]) { pos++; }
        let start = pos;
        while pos < p.len && !is_sep(p[pos]) { pos++; }
        if pos == start { break; }
        let seg = p[start..pos];
        if seg == "." { continue; }
        if seg == ".." {
            if segs.len > 0 && segs[segs.len - 1] != ".." {
                segs.resize(segs.len - 1);
            } else if !rooted {
                segs.push(seg);
            }
            continue;
        }
        segs.push(seg);
    }
}

inline fn path_detail::emit_cleaned(out: u8[>..]&, s: const State&, segs: const (const u8[:])[:]) {
    if s.root_kind == ROOT_POSIX {
        out.push('/');
    } else if s.root_kind == ROOT_DRIVE_REL {
        out.push(s.drive);
        out.push(':');
    } else if s.root_kind == ROOT_DRIVE_ABS {
        out.push(s.drive);
        out.push(':');
        out.push('/');
    } else if s.root_kind == ROOT_UNC {
        out.append("//");
        out.append(s.unc_server);
        out.push('/');
        out.append(s.unc_share);
    }
    if segs.len == 0 {
        if s.root_kind == ROOT_REL || s.root_kind == ROOT_DRIVE_REL { out.push('.'); }
        return;
    }
    for seg, i in segs {
        if i > 0 || s.root_kind == ROOT_UNC { out.push('/'); }
        out.append(seg);
    }
}

// Appends the lexically cleaned form of `p` to `out`: separators normalized
// to `/`, empty and `.` segments removed, `..` resolved without escaping past
// a root, and an empty relative result written as `.`.
fn clean(out: u8[>..]&, p: const u8[:]) {
    var s = path_detail::State {};
    var segs: (const u8[:])[>..] = [];
    path_detail::push_path(s, segs, p);
    path_detail::emit_cleaned(out, s, segs);
}

// Appends the cleaned join of `a` and `b` to `out`. If `b` starts with a root
// or drive prefix, it replaces `a`.
fn join(out: u8[>..]&, a: const u8[:], b: const u8[:]) {
    var s = path_detail::State {};
    var segs: (const u8[:])[>..] = [];
    path_detail::push_path(s, segs, a);
    path_detail::push_path(s, segs, b);
    path_detail::emit_cleaned(out, s, segs);
}

// Appends the cleaned join of `parts` to `out`; `T` is any `u8` array or
// slice type. Any part with a root or drive prefix replaces earlier parts.
fn join<T>(out: u8[>..]&, parts: const T[:]) {
    var s = path_detail::State {};
    var segs: (const u8[:])[>..] = [];
    for i in parts.len {
        path_detail::push_path(s, segs, parts[i]);
    }
    path_detail::emit_cleaned(out, s, segs);
}

// Appends `p` to `out` with its final component's extension replaced by
// `new_ext` (adding a leading `.` when `new_ext` is non-empty and omits one),
// or stripped when `new_ext` is empty. Empty, root-only, `.` and `..` paths
// are appended unchanged.
fn with_ext(out: u8[>..]&, p: const u8[:], new_ext: const u8[:]) {
    let r = path_detail::root_len(p);
    var end = p.len;
    while end > r && path_detail::is_sep(p[end - 1]) { end--; }
    if end == r {
        out.append(p);
        return;
    }
    var sep = end;
    while sep > r && !path_detail::is_sep(p[sep - 1]) { sep--; }
    let b = p[sep..end];
    if b == "." || b == ".." {
        out.append(p);
        return;
    }
    out.append(p[..sep + path_detail::ext_offset(b)]);
    if new_ext.len > 0 {
        if new_ext[0] != '.' { out.push('.'); }
        out.append(new_ext);
    }
}

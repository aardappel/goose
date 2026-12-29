// Path splitting, extension and joining over UTF-8 byte slices (docs/stdlib.md).

namespace path;

import std;

fn path_detail::is_sep(c: u8) -> bool { c == '/' || c == '\\' }

// The bytes of p that name no file of their own: `/`, `C:`, `C:/`.
fn path_detail::root_len(p: const u8[:]) -> n: i64 ensures 0 <= n && n <= p.len {
    let drive = if p.len >= 2 && ascii::is_alpha(p[0]) && p[1] == ':' { 2 } else { 0 };
    return if p.len > drive && is_sep(p[drive]) { drive + 1 } else { drive };
}

// p's directory and its last name, as slices of p without the separators
// between and after them.
fn split(p: const u8[:]) -> const u8[:], const u8[:] {
    let r = path_detail::root_len(p);
    var end = p.len;
    while end > r && path_detail::is_sep(p[end - 1]) { end--; }
    var name = end;
    while name > r && !path_detail::is_sep(p[name - 1]) { name--; }
    var dir = name;
    while dir > r && path_detail::is_sep(p[dir - 1]) { dir--; }
    return p[..dir], p[name..end];
}

// The extension of p's last name with its `.`, or nothing: `.gitignore` has none.
fn ext(p: const u8[:]) -> const u8[:] {
    let _, name = split(p);
    var start = 0;
    while start < name.len && name[start] == '.' { start++; }
    var i = name.len;
    while i > start {
        i--;
        if name[i] == '.' { return name[i..]; }
    }
    return name[..0];
}

// Appends b as seen from the directory a: b itself where it has a root.
fn join(out: u8[>..]&, a: const u8[:], b: const u8[:]) {
    if path_detail::root_len(b) == 0 {
        out.append(a);
        if a.len > 0 && !path_detail::is_sep(a[a.len - 1]) { out.push('/'); }
    }
    out.append(b);
}

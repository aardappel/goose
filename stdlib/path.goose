// Path splitting, extension, joining and normalizing over UTF-8 byte slices
// (docs/stdlib.md). Nothing here touches the filesystem.

namespace path;

import std;

fn path_detail::is_sep(c: u8) -> bool { c == '/' || c == '\\' }

// The bytes of p that name no file of their own: `/`, `C:`, `C:/`.
fn path_detail::root_len(p: const u8[:]) -> i64 {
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

// 1 for `.`, 2 for `..`, 0 for any other component from a inclusive to b exclusive.
fn path_detail::dots(p: const u8[:], a: i64, b: i64) -> i64 {
    if b - a == 1 && p[a] == '.' { return 1; }
    if b - a == 2 && p[a] == '.' && p[a + 1] == '.' { return 2; }
    return 0;
}

// Both sides name a Windows drive, and the letters match ignoring case.
fn path_detail::same_drive(a: const u8[:], b: const u8[:]) -> bool {
    return a.len >= 2 && b.len >= 2 && a[1] == ':' && b[1] == ':'
        && ascii::is_alpha(a[0]) && ascii::is_alpha(b[0]) && (a[0] | 32) == (b[0] | 32);
}

// True when p names a place from a root: `/a`, `\a`, `//server/share`, `C:/a`.
// `a`, `C:a` and `C:` do not.
fn is_absolute(p: const u8[:]) -> bool {
    if p.len >= 1 && path_detail::is_sep(p[0]) { return true; }
    return p.len >= 3 && ascii::is_alpha(p[0]) && p[1] == ':' && path_detail::is_sep(p[2]);
}

// A fresh path. An absolute rel is copied. A drive-relative rel (`C:file`)
// is joined onto base when base names that same drive, and copied otherwise.
// Anything else is joined the way the appending join joins: no cleaning.
fn join(base: const u8[:], rel: const u8[:]) -> u8[>..] {
    var out: u8[>..] = [];
    let root = path_detail::root_len(rel);
    if is_absolute(rel) || (root == 2 && !path_detail::same_drive(base, rel)) {
        out.append(rel);
        return out;
    }
    let tail: const u8[:] = if root == 2 { rel[2..] } else { rel };
    if base.len > 0 && !path_detail::is_sep(base[base.len - 1]) {
        out.append(base);
        out.push('/');
    } else {
        out.append(base);
    }
    out.append(tail);
    return out;
}

// Appends p with `.` and resolvable `..` and repeated separators removed,
// and `\` rewritten to `/`. A leading `//` stays, so a UNC path does not
// collapse into a root path; a `//` left with no names becomes `/`.
fn normalize(out: u8[>..]&, p: const u8[:]) {
    let start = out.len;
    var rooted = false;
    var drive = false;
    var i = 0;
    if p.len >= 2 && path_detail::is_sep(p[0]) && path_detail::is_sep(p[1]) {
        var n = 0;
        while n < p.len && path_detail::is_sep(p[n]) { n++; }
        if n == 2 && n < p.len {
            out.append("//");
            rooted = true;
            i = 2;
        } else {
            out.push('/');
            rooted = true;
            i = n;
        }
    } else if p.len >= 1 && path_detail::is_sep(p[0]) {
        out.push('/');
        rooted = true;
        i = 1;
    } else if p.len >= 2 && ascii::is_alpha(p[0]) && p[1] == ':' {
        out.append(p[..2]);
        i = 2;
        if i < p.len && path_detail::is_sep(p[i]) {
            out.push('/');
            rooted = true;
            i++;
        } else {
            drive = true;
        }
    }
    let floor = out.len;
    while i < p.len {
        while i < p.len && path_detail::is_sep(p[i]) { i++; }
        if i >= p.len { break; }
        var j = i;
        while j < p.len && !path_detail::is_sep(p[j]) { j++; }
        let d = path_detail::dots(p, i, j);
        if d == 1 {
            i = j;
            continue;
        }
        if d == 2 {
            if out.len > floor {
                var k = out.len;
                while k > floor && out[k - 1] != '/' { k--; }
                let top_dotdot = out.len - k == 2 && out[k] == '.' && out[k + 1] == '.';
                if !top_dotdot {
                    if k > floor { k--; }
                    out.resize(k);
                    i = j;
                    continue;
                }
            }
            if rooted {
                i = j;
                continue;
            }
        }
        if out.len > floor { out.push('/'); }
        if d == 2 { out.append(".."); } else { out.append(p[i..j]); }
        i = j;
    }
    // A bare `//` is the same place as `/`, and spelling it `/` is stable.
    if rooted && out.len == floor && floor >= start + 2
        && out[floor - 1] == '/' && out[floor - 2] == '/' {
        out.resize(floor - 1);
    }
    if !rooted && !drive && out.len == floor { out.push('.'); }
}

fn normalize(p: const u8[:]) -> u8[>..] {
    var out: u8[>..] = [];
    normalize(out, p);
    return out;
}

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

// Whether p names a place from a root, rather than from a current
// directory: `/a` and `C:/a` do, `a`, `C:a` and `C:` do not.
fn is_abs(p: const u8[:]) -> bool {
    let r = path_detail::root_len(p);
    return r > 0 && path_detail::is_sep(p[r - 1]);
}

// Appends p with `.` and resolvable `..` components and repeated
// separators removed and `\` rewritten to `/`, so equal places spell
// alike: `a/./b/../c` gives `a/c`. A leading `../` of a relative path
// stays, `..` at a root is dropped, and a path with nothing left gives
// `.`, its root, or its drive. Nothing touches the filesystem, so a
// `..` after a symbolic link is resolved as written.
fn normalize(out: u8[>..]&, p: const u8[:]) {
    let r = path_detail::root_len(p);
    let abs = r > 0 && path_detail::is_sep(p[r - 1]);
    if r == 1 {
        out.push('/');
    } else if r >= 2 {
        out.append(p[..2]);
        if abs { out.push('/'); }
    }
    let floor = out.len;
    var i = r;
    while i < p.len {
        while i < p.len && path_detail::is_sep(p[i]) { i++; }
        if i >= p.len { break; }
        var j = i;
        while j < p.len && !path_detail::is_sep(p[j]) { j++; }
        let name = p[i..j];
        i = j;
        if name == "." {
            continue;
        }
        if name == ".." && out.len > floor {
            var k = out.len;
            while k > floor && out[k - 1] != '/' { k--; }
            if out[k..] != ".." {
                out.resize(if k > floor { k - 1 } else { floor });
                continue;
            }
        }
        if name == ".." && abs { continue; }
        if out.len > floor { out.push('/'); }
        out.append(name);
    }
    if out.len == floor && r == 0 { out.push('.'); }
}

// Appends p made absolute against the directory cwd and normalized, so
// it can key a table of files: an absolute p is normalized as it is, a
// drive-relative `C:a` against a cwd on drive C, and any other p joined
// onto cwd first. A relative cwd, or a drive p has no cwd for, gives
// the normalized path as written.
fn absolute(out: u8[>..]&, cwd: const u8[:], p: const u8[:]) {
    if is_abs(p) {
        normalize(out, p);
        return;
    }
    var joined: u8[>..] = [];
    if path_detail::root_len(p) == 2 {
        if is_abs(cwd) && path_detail::root_len(cwd) >= 2
            && (cwd[0] | 32) == (p[0] | 32) {
            join(joined, cwd, p[2..]);
            normalize(out, joined);
        } else {
            normalize(out, p);
        }
        return;
    }
    join(joined, cwd, p);
    normalize(out, joined);
}

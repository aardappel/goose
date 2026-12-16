// runtime-debug: stdlib/path.goose lexical path inspection, cleaning,
// joining and extension rewriting across POSIX, Windows drive, UNC, dotfile,
// UTF-8, deep-nesting and builder-append cases.
import std;
import path;

fn check_eq(label: const u8[:], got: const u8[:], want: const u8[:]) {
    if got != want {
        abort(str(label, ": got '", got, "', want '", want, "'"));
    }
}

fn check_bool(label: const u8[:], got: bool, want: bool) {
    if got != want {
        abort(str(label, ": got ", got, ", want ", want));
    }
}

fn check_split(p: const u8[:], want_dir: const u8[:], want_base: const u8[:]) {
    let d, b = path::split(p);
    check_eq(str("split dir(", p, ")"), d, want_dir);
    check_eq(str("split base(", p, ")"), b, want_base);
    check_eq(str("dir(", p, ")"), path::dir(p), want_dir);
    check_eq(str("base(", p, ")"), path::base(p), want_base);
}

fn check_ext_stem(p: const u8[:], want_stem: const u8[:], want_ext: const u8[:]) {
    let s = path::stem(p);
    let e = path::ext(p);
    check_eq(str("stem(", p, ")"), s, want_stem);
    check_eq(str("ext(", p, ")"), e, want_ext);
    // Invariant: stem(p) + ext(p) == base(p).
    check_eq(str("stem+ext(", p, ")"), str(s, e), path::base(p));
}

fn check_clean(p: const u8[:], want: const u8[:]) {
    var out: u8[>..] = [];
    out.append("[");
    path::clean(out, p);
    out.push(']');
    check_eq(str("clean(", p, ")"), out, str("[", want, "]"));

    // Idempotence: clean(clean(p)) == clean(p).
    var again: u8[>..] = [];
    path::clean(again, want);
    check_eq(str("clean idempotent(", p, ")"), again, want);

    // Round-trip: collecting each_part(clean(p)) and joining reproduces clean(p).
    var parts: (const u8[:])[>..] = [];
    path::each_part(want) { parts.push(it); };
    var rt: u8[>..] = [];
    path::join(rt, parts);
    check_eq(str("each_part->join(", want, ")"), rt, want);
}

fn check_clean_idempotent(p: const u8[:], want: const u8[:]) {
    var out: u8[>..] = [];
    out.append("[");
    path::clean(out, p);
    out.push(']');
    check_eq(str("clean(", p, ")"), out, str("[", want, "]"));

    // Idempotence: clean(clean(p)) == clean(p).
    var again: u8[>..] = [];
    path::clean(again, want);
    check_eq(str("clean idempotent(", p, ")"), again, want);
}

fn check_clean_rel_drive(p: const u8[:], want: const u8[:]) {
    check_clean_idempotent(p, want);
    check_bool(str("is_abs(clean(", p, "))"), path::is_abs(want), false);
    check_eq(str("root(clean(", p, "))"), path::root(want), "");
}

fn check_join2(a: const u8[:], b: const u8[:], want: const u8[:]) {
    var out: u8[>..] = [];
    out.append("<<");
    path::join(out, a, b);
    out.append(">>");
    check_eq(str("join(", a, ", ", b, ")"), out, str("<<", want, ">>"));
}

fn check_with_ext(p: const u8[:], new_ext: const u8[:], want: const u8[:]) {
    var out: u8[>..] = [];
    out.append("(");
    path::with_ext(out, p, new_ext);
    out.push(')');
    check_eq(str("with_ext(", p, ", ", new_ext, ")"), out, str("(", want, ")"));
}

fn check_parts(p: const u8[:], want: const u8[:]) {
    var got: u8[>..] = [];
    var n = 0;
    path::each_part(p) { part =>
        if n > 0 { got.push('|'); }
        got.append(part);
        n++;
    };
    check_eq(str("each_part(", p, ")"), got, want);
}

fn first_long_part(p: const u8[:]) -> const u8[:] {
    path::each_part(p) { part =>
        if part.len >= 4 { return part; }
    };
    return "";
}

fn main() {
    // ---- is_abs and root --------------------------------------------------
    check_bool("abs empty", path::is_abs(""), false);
    check_bool("abs rel", path::is_abs("a/b"), false);
    check_bool("abs dot", path::is_abs("./a"), false);
    check_bool("abs dotdot", path::is_abs("../a"), false);
    check_bool("abs posix", path::is_abs("/"), true);
    check_bool("abs posix path", path::is_abs("/a/b"), true);
    check_bool("abs backslash", path::is_abs("\\a\\b"), true);
    check_bool("abs unc slash", path::is_abs("//server/share/a"), true);
    check_bool("abs unc back", path::is_abs("\\\\server\\share\\a"), true);
    check_bool("abs drive rel bare", path::is_abs("C:"), false);
    check_bool("abs drive rel", path::is_abs("C:a/b"), false);
    check_bool("abs drive slash", path::is_abs("C:/"), true);
    check_bool("abs drive back", path::is_abs("c:\\a\\b"), true);
    check_bool("abs non-alpha drive", path::is_abs("1:/a"), false);
    check_bool("abs non-ascii drive", path::is_abs("ä:/a"), false);

    check_eq("root empty", path::root(""), "");
    check_eq("root rel", path::root("a/b"), "");
    check_eq("root posix", path::root("/"), "/");
    check_eq("root posix path", path::root("/a/b"), "/");
    check_eq("root triple slash", path::root("///a/b"), "/");
    check_eq("root back", path::root("\\a\\b"), "\\");
    check_eq("root double slash only", path::root("//"), "/");
    check_eq("root unc no share", path::root("//server"), "/");
    check_eq("root unc trailing only", path::root("//server/"), "/");
    check_eq("root unc empty share", path::root("//server//share"), "/");
    check_eq("root unc exact", path::root("//server/share"), "//server/share");
    check_eq("root unc trail", path::root("//server/share/"), "//server/share");
    check_eq("root unc path", path::root("//server/share/a/b"), "//server/share");
    check_eq("root unc back", path::root("\\\\server\\share\\a"), "\\\\server\\share");
    check_eq("root unc mixed", path::root("//server\\share/a"), "//server\\share");
    check_eq("root unc utf8", path::root("//сервер/шара/файл"), "//сервер/шара");
    check_eq("root drive bare", path::root("C:"), "C:");
    check_eq("root drive rel", path::root("C:a/b"), "C:");
    check_eq("root drive slash", path::root("C:/"), "C:/");
    check_eq("root drive path", path::root("C:/a/b"), "C:/");
    check_eq("root drive multi slash", path::root("C:///a"), "C:/");
    check_eq("root drive back", path::root("d:\\a\\b"), "d:\\");
    check_eq("root non-alpha drive", path::root("1:/a"), "");
    check_eq("root non-ascii drive", path::root("ä:/a"), "");

    // ---- split, dir, base -------------------------------------------------
    check_split("", "", "");
    check_split("/", "/", "");
    check_split("///", "/", "");
    check_split("\\", "\\", "");
    check_split("foo", "", "foo");
    check_split("foo/", "", "foo");
    check_split("foo///", "", "foo");
    check_split("foo\\", "", "foo");
    check_split("/foo", "/", "foo");
    check_split("/foo/", "/", "foo");
    check_split("///foo///", "/", "foo");
    check_split("a/b", "a", "b");
    check_split("a/b/", "a", "b");
    check_split("a///b///", "a", "b");
    check_split("a\\b\\c\\", "a\\b", "c");
    check_split("/a/b/c", "/a/b", "c");
    check_split("/a/b/c/", "/a/b", "c");
    check_split("///a///b", "///a", "b");
    check_split(".", "", ".");
    check_split("./", "", ".");
    check_split("..", "", "..");
    check_split("../", "", "..");
    check_split("a/.", "a", ".");
    check_split("a/..", "a", "..");
    check_split("C:", "C:", "");
    check_split("C:foo", "C:", "foo");
    check_split("C:foo/", "C:", "foo");
    check_split("C:a/b", "C:a", "b");
    check_split("C:/", "C:/", "");
    check_split("C:///", "C:/", "");
    check_split("C:/foo", "C:/", "foo");
    check_split("C:///foo/", "C:/", "foo");
    check_split("C:\\a\\b\\", "C:\\a", "b");
    check_split("//server/share", "//server/share", "");
    check_split("//server/share/", "//server/share", "");
    check_split("//server/share///", "//server/share", "");
    check_split("//server/share/foo", "//server/share", "foo");
    check_split("//server/share///foo/", "//server/share", "foo");
    check_split("//server/share/a/b", "//server/share/a", "b");
    check_split("\\\\server\\share\\a\\b\\", "\\\\server\\share\\a", "b");
    check_split("日本語/ファイル.txt", "日本語", "ファイル.txt");

    // Repeated dir() reaches a fixed point at root or empty.
    var cur: const u8[:] = "/a/b/c";
    cur = path::dir(cur);
    check_eq("climb 1", cur, "/a/b");
    cur = path::dir(cur);
    check_eq("climb 2", cur, "/a");
    cur = path::dir(cur);
    check_eq("climb 3", cur, "/");
    cur = path::dir(cur);
    check_eq("climb 4", cur, "/");

    // ---- ext and stem -----------------------------------------------------
    check_ext_stem("", "", "");
    check_ext_stem("/", "", "");
    check_ext_stem("C:/", "", "");
    check_ext_stem("//server/share", "", "");
    check_ext_stem("foo", "foo", "");
    check_ext_stem("foo.txt", "foo", ".txt");
    check_ext_stem("a/b/foo.txt", "foo", ".txt");
    check_ext_stem("a/b/foo.txt/", "foo", ".txt");
    check_ext_stem("archive.tar.gz", "archive.tar", ".gz");
    check_ext_stem(".gitignore", ".gitignore", "");
    check_ext_stem("a/b/.gitignore", ".gitignore", "");
    check_ext_stem(".bashrc.bak", ".bashrc", ".bak");
    check_ext_stem(".", ".", "");
    check_ext_stem("..", "..", "");
    check_ext_stem("...", "...", "");
    check_ext_stem("a/.", ".", "");
    check_ext_stem("a/..", "..", "");
    check_ext_stem("..hidden", "..hidden", "");
    check_ext_stem("..hidden.txt", "..hidden", ".txt");
    check_ext_stem("foo.", "foo", ".");
    check_ext_stem("dir.d/file", "file", "");
    check_ext_stem("dir.d/", "dir", ".d");
    check_ext_stem("C:\\dir.v1\\résumé.tar.gz", "résumé.tar", ".gz");

    // ---- each_part --------------------------------------------------------
    check_parts("", "");
    check_parts("/", "/");
    check_parts("///", "/");
    check_parts("/a/b/c", "/|a|b|c");
    check_parts("/a//b///c/", "/|a|b|c");
    check_parts("a/./b/../c", "a|.|b|..|c");
    check_parts("C:/a\\b/c\\", "C:/|a|b|c");
    check_parts("C:///a//b", "C:/|a|b");
    check_parts("C:a/b", "C:|a|b");
    check_parts("C:", "C:");
    check_parts("//server/share", "//server/share");
    check_parts("//server/share///a/b/", "//server/share|a|b");
    check_parts("\\\\server\\share\\a\\b", "\\\\server\\share|a|b");
    check_parts("日本語/café/file.txt", "日本語|café|file.txt");

    // Block `return` exits the enclosing function early.
    check_eq("early return hit", first_long_part("/a/bb/cccc/ddddd"), "cccc");
    check_eq("early return miss", first_long_part("/a/bb/ccc"), "");

    // ---- clean ------------------------------------------------------------
    check_clean("", ".");
    check_clean(".", ".");
    check_clean("./.", ".");
    check_clean("./a/./b/.", "a/b");
    check_clean("a//b///c/", "a/b/c");
    check_clean("a\\b\\c\\", "a/b/c");
    check_clean("..", "..");
    check_clean("../..", "../..");
    check_clean("a/..", ".");
    check_clean("a/../..", "..");
    check_clean("a/b/..", "a");
    check_clean("a/b/../..", ".");
    check_clean("a/b/../../..", "..");
    check_clean("../a/..", "..");
    check_clean("../a/../b", "../b");
    check_clean("../../a/b/../..", "../..");
    check_clean("..a/a../.../.a", "..a/a../.../.a");
    check_clean("/", "/");
    check_clean("///", "/");
    check_clean("\\", "/");
    check_clean("/.", "/");
    check_clean("/..", "/");
    check_clean("/../..", "/");
    check_clean("/a/..", "/");
    check_clean("/a/../..", "/");
    check_clean("/a/b/../c/", "/a/c");
    check_clean("/a/b/../../..", "/");
    check_clean("///a//b/../c", "/a/c");
    check_clean("//server", "/server");
    check_clean("//server/", "/server");
    check_clean("//server//share", "/server/share");
    check_clean("C:", "C:.");
    check_clean("C:.", "C:.");
    check_clean("C:a/..", "C:.");
    check_clean("C:a/b/../c", "C:a/c");
    check_clean("C:../a", "C:../a");
    check_clean("C:a/../..", "C:..");
    check_clean("C:/", "C:/");
    check_clean("C:\\", "C:/");
    check_clean("C:///..", "C:/");
    check_clean("C:/a/../..", "C:/");
    check_clean("c:\\a\\b\\..\\c\\", "c:/a/c");
    check_clean("//server/share", "//server/share");
    check_clean("//server/share/", "//server/share");
    check_clean("//server/share/.", "//server/share");
    check_clean("//server/share/..", "//server/share");
    check_clean("//server/share/a/../..", "//server/share");
    check_clean("\\\\server\\share\\a\\..\\b\\", "//server/share/b");
    check_clean("café/naïve/../résumé.tar.gz", "café/résumé.tar.gz");

    // Relative paths whose first surviving segment starts with `<alpha>:` must
    // stay relative (`./` guard), never escalate to a drive prefix, and remain
    // idempotent under clean().
    check_clean_rel_drive("./C:", "./C:");
    check_clean_rel_drive("./C:/foo", "./C:/foo");
    check_clean_rel_drive("a/../C:/foo", "./C:/foo");
    check_clean_rel_drive("./a:b", "./a:b");
    check_clean_rel_drive("./z:", "./z:");
    check_clean_rel_drive("./C:/a/..", "./C:");
    check_clean_rel_drive("./C:/../D:/x", "./D:/x");
    check_clean_rel_drive("./C:/../../D:", "../D:");
    check_clean_rel_drive("../C:/foo", "../C:/foo");
    check_clean("./C:/..", ".");
    check_clean("./C:/a/../..", ".");
    check_clean("./C:/../foo", "foo");
    check_clean("./1:foo", "1:foo");
    check_clean_idempotent("C:a/../D:/b", "C:D:/b");
    check_eq("root(C:D:/b)", path::root("C:D:/b"), "C:");
    check_clean_idempotent("/a/../C:/foo", "/C:/foo");
    check_eq("root(/C:/foo)", path::root("/C:/foo"), "/");

    // ---- join (2-arg and generic slice) -----------------------------------
    check_join2("", "", ".");
    check_join2("", "a", "a");
    check_join2("a", "", "a");
    check_join2("a", "b", "a/b");
    check_join2("a/", "/b", "/b");
    check_join2("a/b", "c/d", "a/b/c/d");
    check_join2("a/b", "../c", "a/c");
    check_join2("a", "..", ".");
    check_join2("/a", "..", "/");
    check_join2("/", "a/b", "/a/b");
    check_join2("/", "/a/b", "/a/b");
    check_join2("a/b", "/c/d", "/c/d");
    check_join2("a/b", "\\c\\d", "/c/d");
    check_join2("a/b", "C:/c/d", "C:/c/d");
    check_join2("C:/a/b", "D:/c", "D:/c");
    check_join2("C:/a/b", "/c", "/c");
    check_join2("C:/a/b", "c/d", "C:/a/b/c/d");
    check_join2("C:/a", "../../b", "C:/b");
    check_join2("C:", "a/b", "C:a/b");
    check_join2("C:a", "b", "C:a/b");
    check_join2("C:a", "../../b", "C:../b");
    check_join2("a/b", "C:foo", "C:foo");
    check_join2("C:/a", "D:foo", "D:foo");
    check_join2("a/b", "//server/share/c", "//server/share/c");
    check_join2("//server/share", "a/b", "//server/share/a/b");
    check_join2("//server/share/a", "../../b", "//server/share/b");
    check_join2("\\\\server\\share\\a", "..\\b", "//server/share/b");
    check_join2("a", "../C:/foo", "./C:/foo");
    check_join2("a", "../C:", "./C:");
    check_join2("a", "../a:b", "./a:b");
    check_join2("a", "C:", "C:.");
    check_join2("a", "./C:/foo", "a/C:/foo");

    var jr1: u8[>..] = [];
    path::join(jr1, "a", "../C:/foo");
    check_bool("join rel->drive is_abs", path::is_abs(jr1), false);
    check_eq("join rel->drive root", path::root(jr1), "");
    var jr1_again: u8[>..] = [];
    path::clean(jr1_again, jr1);
    check_eq("join rel->drive idempotent", jr1_again, jr1);

    var jr2: u8[>..] = [];
    path::join(jr2, "a", "../C:");
    check_bool("join rel->drive bare is_abs", path::is_abs(jr2), false);
    check_eq("join rel->drive bare root", path::root(jr2), "");
    var jr2_again: u8[>..] = [];
    path::clean(jr2_again, jr2);
    check_eq("join rel->drive bare idempotent", jr2_again, jr2);

    var jr3: u8[>..] = [];
    path::join(jr3, ["./C:", "..", "foo"]);
    check_eq("join pop guarded seg", jr3, "foo");

    var jr4: u8[>..] = [];
    path::join(jr4, ["./C:", "..", "../D:"]);
    check_eq("join pop guarded to dotdot", jr4, "../D:");

    var jr5: u8[>..] = [];
    path::join(jr5, ["./C:", "..", "..", "D:"]);
    check_eq("join drive part resets", jr5, "D:.");

    // Generic join<T> with string literal arrays, const slices, mutable
    // slices, growable buffers, and empty slice.
    var j1: u8[>..] = [];
    path::join(j1, ["dir", "sub", "..", "file.txt"]);
    check_eq("join lit array", j1, "dir/file.txt");

    var j2: u8[>..] = [];
    path::join(j2, ["a", "/b", "c", "D:\\x", "y", "..", "z"]);
    check_eq("join lit resets", j2, "D:/x/z");

    var empty_parts: (const u8[:])[>..] = [];
    var j3: u8[>..] = [];
    j3.append("pre:");
    path::join(j3, empty_parts);
    check_eq("join empty slice", j3, "pre:.");

    var dyn_a: u8[>..] = [];
    dyn_a.append("/var/log/");
    var dyn_b: u8[>..] = [];
    dyn_b.append("app/../service.log");
    let slice_arr: u8[:][2] = [dyn_a[..], dyn_b[..]];
    var j4: u8[>..] = [];
    path::join(j4, slice_arr);
    check_eq("join mut slices", j4, "/var/log/service.log");

    var fixed_arr: u8[3][3] = ["foo", "bar", "baz"];
    var j5: u8[>..] = [];
    path::join(j5, fixed_arr);
    check_eq("join fixed arrays", j5, "foo/bar/baz");

    let const_fixed: const u8[3][3] = ["foo", "bar", "baz"];
    var j5c: u8[>..] = [];
    path::join(j5c, const_fixed);
    check_eq("join const fixed arrays", j5c, "foo/bar/baz");

    var const_slices: (const u8[:])[>..] = [];
    const_slices.push("C:\\Users");
    const_slices.push("alice");
    const_slices.push("docs\\..\\notes.md");
    var j6: u8[>..] = [];
    path::join(j6, const_slices);
    check_eq("join const slices", j6, "C:/Users/alice/notes.md");

    let ro_view: const (const u8[:])[:] = const_slices[..];
    var j7: u8[>..] = [];
    path::join(j7, ro_view);
    check_eq("join const view", j7, "C:/Users/alice/notes.md");

    var bounded_parts: (u8[..16])[>..] = [];
    var gp0: u8[..16] = [];
    gp0.append("alpha/beta");
    var gp1: u8[..16] = [];
    gp1.append("../gamma/");
    var gp2: u8[..16] = [];
    gp2.append("delta.txt");
    bounded_parts.push(gp0);
    bounded_parts.push(gp1);
    bounded_parts.push(gp2);
    var j7g: u8[>..] = [];
    path::join(j7g, bounded_parts);
    check_eq("join bounded buffers", j7g, "alpha/gamma/delta.txt");

    // ---- with_ext ---------------------------------------------------------
    check_with_ext("a/b.txt", ".md", "a/b.md");
    check_with_ext("a/b.txt", "md", "a/b.md");
    check_with_ext("a/b.txt", "", "a/b");
    check_with_ext("a/b", ".md", "a/b.md");
    check_with_ext("a/b", "md", "a/b.md");
    check_with_ext("a/b", "", "a/b");
    check_with_ext("a/b.txt", "tar.gz", "a/b.tar.gz");
    check_with_ext("a/b.txt", ".tar.gz", "a/b.tar.gz");
    check_with_ext("a/b.txt", ".", "a/b.");
    check_with_ext("archive.tar.gz", ".xz", "archive.tar.xz");
    check_with_ext("archive.tar.gz", "", "archive.tar");
    check_with_ext(".gitignore", ".bak", ".gitignore.bak");
    check_with_ext(".gitignore", "", ".gitignore");
    check_with_ext(".bashrc.bak", ".old", ".bashrc.old");
    check_with_ext(".bashrc.bak", "", ".bashrc");
    check_with_ext("foo.", ".txt", "foo.txt");
    check_with_ext("foo.", "", "foo");
    check_with_ext("dir.v1/file", ".txt", "dir.v1/file.txt");
    check_with_ext("dir.v1/file", "", "dir.v1/file");
    check_with_ext("a/b.txt/", ".md", "a/b.md");
    check_with_ext("a/b.txt///", ".md", "a/b.md");
    check_with_ext("a/b.txt///", "", "a/b");
    check_with_ext("foo..", ".txt", "foo..txt");
    check_with_ext("foo..", "", "foo.");
    check_with_ext("...", ".txt", "....txt");
    check_with_ext("...", "", "...");
    check_with_ext("C:\\dir\\file.txt", ".rs", "C:\\dir\\file.rs");
    check_with_ext("C:file.txt", ".rs", "C:file.rs");
    check_with_ext("//server/share/file.txt", ".rs", "//server/share/file.rs");
    check_with_ext("//server/share", ".rs", "//server/share");
    check_with_ext("/", ".rs", "/");
    check_with_ext("C:/", ".rs", "C:/");
    check_with_ext("C:", ".rs", "C:");
    check_with_ext("", ".rs", "");
    check_with_ext(".", ".rs", ".");
    check_with_ext("..", ".rs", "..");
    check_with_ext("a/.", ".rs", "a/.");
    check_with_ext("a/./", ".rs", "a/./");
    check_with_ext("a/..", ".rs", "a/..");
    check_with_ext("a/..//", ".rs", "a/..//");
    check_with_ext("日本語/ファイル.txt", ".md", "日本語/ファイル.md");

    // ---- deep path (iterative stack, linear time) -------------------------
    var deep: u8[>..] = [];
    deep.push('/');
    for i in 1000 {
        deep.append("seg/");
    }
    for i in 999 {
        deep.append("../");
    }
    deep.append("leaf.txt");
    var cleaned_deep: u8[>..] = [];
    path::clean(cleaned_deep, deep);
    check_eq("deep clean", cleaned_deep, "/seg/leaf.txt");

    // ---- mutable buffer inputs and multi-part edge cases ------------------
    var dyn_path: u8[>..] = [];
    dyn_path.append("C:\\work\\project\\README.tar.gz");
    check_bool("mut is_abs", path::is_abs(dyn_path), true);
    check_eq("mut root", path::root(dyn_path), "C:\\");
    check_eq("mut dir", path::dir(dyn_path), "C:\\work\\project");
    check_eq("mut base", path::base(dyn_path), "README.tar.gz");
    check_eq("mut stem", path::stem(dyn_path), "README.tar");
    check_eq("mut ext", path::ext(dyn_path), ".gz");
    var dyn_clean: u8[>..] = [];
    path::clean(dyn_clean, dyn_path);
    check_eq("mut clean", dyn_clean, "C:/work/project/README.tar.gz");
    var dyn_ext: u8[>..] = [];
    path::with_ext(dyn_ext, dyn_path, ".xz");
    check_eq("mut with_ext", dyn_ext, "C:\\work\\project\\README.tar.xz");

    var j8: u8[>..] = [];
    path::join(j8, ["", "", ""]);
    check_eq("join all empty", j8, ".");

    var j9: u8[>..] = [];
    path::join(j9, ["C:/a", "//srv/sh/b", "..", "..", "c"]);
    check_eq("join drive->unc clamp", j9, "//srv/sh/c");

    var j10: u8[>..] = [];
    path::join(j10, ["//srv/sh/a", "C:", "b", "..", "..", "c"]);
    check_eq("join unc->drive_rel climb", j10, "C:../c");

    // ---- NUL bytes and invalid UTF-8 byte slices --------------------------
    var nul_path: u8[>..] = [];
    nul_path.append("a/b");
    nul_path.push(0);
    nul_path.append("c/f");
    nul_path.push(0);
    nul_path.append(".tx");
    nul_path.push(0);
    check_bool("nul is_abs", path::is_abs(nul_path), false);
    check_eq("nul root", path::root(nul_path), "");
    var nul_dir: u8[>..] = [];
    nul_dir.append("a/b");
    nul_dir.push(0);
    nul_dir.append("c");
    var nul_base: u8[>..] = [];
    nul_base.append("f");
    nul_base.push(0);
    nul_base.append(".tx");
    nul_base.push(0);
    var nul_stem: u8[>..] = [];
    nul_stem.append("f");
    nul_stem.push(0);
    var nul_ext: u8[>..] = [];
    nul_ext.append(".tx");
    nul_ext.push(0);
    check_split(nul_path, nul_dir, nul_base);
    check_ext_stem(nul_path, nul_stem, nul_ext);

    var nul_parts: i64 = 0;
    path::each_part(nul_path) { _ => nul_parts++; };
    if nul_parts != 3 { abort("nul each_part count"); }

    var nul_clean: u8[>..] = [];
    path::clean(nul_clean, nul_path);
    check_eq("nul clean", nul_clean, nul_path);

    var nul_join: u8[>..] = [];
    path::join(nul_join, nul_dir, nul_base);
    check_eq("nul join", nul_join, nul_path);

    var nul_wext: u8[>..] = [];
    path::with_ext(nul_wext, nul_path, ".md");
    var nul_wext_want: u8[>..] = [];
    nul_wext_want.append(nul_dir);
    nul_wext_want.push('/');
    nul_wext_want.append(nul_stem);
    nul_wext_want.append(".md");
    check_eq("nul with_ext", nul_wext, nul_wext_want);

    var nul_drive: u8[>..] = [];
    nul_drive.append("./C:");
    nul_drive.push(0);
    var nul_drive_clean: u8[>..] = [];
    path::clean(nul_drive_clean, nul_drive);
    check_eq("nul rel drive clean", nul_drive_clean, nul_drive);
    check_eq("nul rel drive root", path::root(nul_drive_clean), "");

    // Invalid UTF-8 bytes (0xFF, 0xFE, 0x80, 0xC0).
    let bad_utf8: u8[14] = [
        0xFF, ':', '/', 0xFE, 0x80, '/', '.', '.', '/', 0xC0, '.', 0x80, 0xFF, '/'
    ];
    check_bool("bad utf8 is_abs", path::is_abs(bad_utf8), false);
    check_eq("bad utf8 root", path::root(bad_utf8), "");
    let bad_dir_want: u8[10] = [0xFF, ':', '/', 0xFE, 0x80, '/', '.', '.', '/', 0xC0];
    let bad_dir_prefix: u8[8] = [0xFF, ':', '/', 0xFE, 0x80, '/', '.', '.'];
    let bad_base_want: u8[4] = [0xC0, '.', 0x80, 0xFF];
    let bad_stem_want: u8[1] = [0xC0];
    let bad_ext_want: u8[3] = ['.', 0x80, 0xFF];
    check_split(bad_utf8, bad_dir_prefix, bad_base_want);
    check_ext_stem(bad_utf8, bad_stem_want, bad_ext_want);

    var bad_parts: i64 = 0;
    path::each_part(bad_utf8) { _ => bad_parts++; };
    if bad_parts != 4 { abort("bad utf8 each_part count"); }

    var bad_clean: u8[>..] = [];
    path::clean(bad_clean, bad_utf8);
    let bad_clean_want: u8[7] = [0xFF, ':', '/', 0xC0, '.', 0x80, 0xFF];
    check_eq("bad utf8 clean", bad_clean, bad_clean_want);

    var bad_join: u8[>..] = [];
    path::join(bad_join, bad_dir_want[..2], bad_base_want);
    let bad_join_want: u8[7] = [0xFF, ':', '/', 0xC0, '.', 0x80, 0xFF];
    check_eq("bad utf8 join", bad_join, bad_join_want);

    var bad_wext: u8[>..] = [];
    path::with_ext(bad_wext, bad_utf8, ".bin");
    var bad_wext_want: u8[>..] = [];
    bad_wext_want.append(bad_dir_want);
    bad_wext_want.append(".bin");
    check_eq("bad utf8 with_ext", bad_wext, bad_wext_want);

    // ---- builder append preservation across multiple calls ----------------
    var multi: u8[>..] = [];
    path::clean(multi, "a/./b/");
    multi.push(';');
    path::join(multi, "/root", "sub/../leaf.txt");
    multi.push(';');
    path::join(multi, ["x/y", "/reset/z"]);
    multi.push(';');
    path::clean(multi, "./C:/..");
    multi.push(';');
    path::with_ext(multi, "c/d.old", ".new");
    check_eq("multi append", multi, "a/b;/root/leaf.txt;/reset/z;.;c/d.new");

    print("ok");
}

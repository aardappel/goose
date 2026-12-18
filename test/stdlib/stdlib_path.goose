// runtime-debug: stdlib/path.goose split, ext, non-cleaning join, is_abs,
// normalize, and absolute across POSIX, Windows drive, dotfile,
// trailing/multiple-separator, empty, UTF-8, arbitrary-byte, and
// builder-append cases.
import std;
import path;

fn check_eq(label: const u8[:], got: const u8[:], want: const u8[:]) {
    if got != want {
        abort(str(label, ": got '", got, "', want '", want, "'"));
    }
}

fn check_split(p: const u8[:], want_dir: const u8[:], want_name: const u8[:]) {
    let d, n = path::split(p);
    check_eq(str("split dir(", p, ")"), d, want_dir);
    check_eq(str("split name(", p, ")"), n, want_name);
}

fn check_ext(p: const u8[:], want_ext: const u8[:]) {
    check_eq(str("ext(", p, ")"), path::ext(p), want_ext);
}

fn check_join(a: const u8[:], b: const u8[:], want: const u8[:]) {
    var out: u8[>..] = [];
    out.append("<<");
    path::join(out, a, b);
    out.append(">>");
    check_eq(str("join(", a, ", ", b, ")"), out, str("<<", want, ">>"));
}

fn check_is_abs(p: const u8[:], want: bool) {
    if path::is_abs(p) != want {
        abort(str("is_abs(", p, "): got ", path::is_abs(p), ", want ", want));
    }
}

fn check_normalize(p: const u8[:], want: const u8[:]) {
    var out: u8[>..] = [];
    out.append("<<");
    path::normalize(out, p);
    out.append(">>");
    check_eq(str("normalize(", p, ")"), out, str("<<", want, ">>"));
    // Normalizing twice spells the same, so it can key a table.
    var again: u8[>..] = [];
    path::normalize(again, want);
    check_eq(str("normalize again(", want, ")"), again, want);
}

fn check_absolute(cwd: const u8[:], p: const u8[:], want: const u8[:]) {
    var out: u8[>..] = [];
    out.append("<<");
    path::absolute(out, cwd, p);
    out.append(">>");
    check_eq(str("absolute(", cwd, ", ", p, ")"), out, str("<<", want, ">>"));
}

fn test_split() {
    // Empty and relative paths.
    check_split("", "", "");
    check_split("a", "", "a");
    check_split("a/", "", "a");
    check_split("a///", "", "a");
    check_split("a\\", "", "a");
    check_split("a\\\\", "", "a");
    check_split("a/b", "a", "b");
    check_split("a/b/", "a", "b");
    check_split("a/b///", "a", "b");
    check_split("a///b", "a", "b");
    check_split("a///b///", "a", "b");
    check_split("a\\b", "a", "b");
    check_split("a\\b\\", "a", "b");
    check_split("a/b/c", "a/b", "c");
    check_split("a/b///c//", "a/b", "c");
    check_split("a\\b/c\\", "a\\b", "c");
    check_split("a/b\\c/", "a/b", "c");

    // Dots and dotfiles.
    check_split(".", "", ".");
    check_split("..", "", "..");
    check_split(".gitignore", "", ".gitignore");
    check_split("a/.", "a", ".");
    check_split("a/..", "a", "..");
    check_split("a/.gitignore", "a", ".gitignore");
    check_split("a/.a.b/", "a", ".a.b");

    // POSIX and leading-backslash roots.
    check_split("/", "/", "");
    check_split("///", "/", "");
    check_split("\\", "\\", "");
    check_split("\\\\\\", "\\", "");
    check_split("/a", "/", "a");
    check_split("/a/", "/", "a");
    check_split("///a", "/", "a");
    check_split("///a///", "/", "a");
    check_split("/a/b", "/a", "b");
    check_split("/a/b/", "/a", "b");
    check_split("/a///b///", "/a", "b");
    check_split("\\a\\b\\", "\\a", "b");
    check_split("//server", "/", "server");
    check_split("//server/share", "//server", "share");

    // Windows drive roots (`C:`, `C:/`, `C:\`).
    check_split("C:", "C:", "");
    check_split("c:", "c:", "");
    check_split("C:a", "C:", "a");
    check_split("C:a/", "C:", "a");
    check_split("C:a/b", "C:a", "b");
    check_split("C:a///b//", "C:a", "b");
    check_split("C:/", "C:/", "");
    check_split("C:///", "C:/", "");
    check_split("C:\\", "C:\\", "");
    check_split("C:\\\\", "C:\\", "");
    check_split("C:/a", "C:/", "a");
    check_split("C:///a///", "C:/", "a");
    check_split("C:/a/b", "C:/a", "b");
    check_split("C:\\a\\b\\", "C:\\a", "b");
    check_split("z:\\dir\\file.txt", "z:\\dir", "file.txt");

    // Non-ASCII / non-alpha drive prefixes are plain names.
    check_split("1:", "", "1:");
    check_split("1:/a", "1:", "a");
    check_split("ä:/a", "ä:", "a");

    // Repeated split walks up to a fixed root.
    var cur:  const u8[:] = "/a/b/c";
    var name: const u8[:] = "";
    cur, name = path::split(cur);
    check_eq("walk /1 d", cur, "/a/b");
    check_eq("walk /1 n", name, "c");
    cur, name = path::split(cur);
    check_eq("walk /2 d", cur, "/a");
    check_eq("walk /2 n", name, "b");
    cur, name = path::split(cur);
    check_eq("walk /3 d", cur, "/");
    check_eq("walk /3 n", name, "a");
    cur, name = path::split(cur);
    check_eq("walk /4 d", cur, "/");
    check_eq("walk /4 n", name, "");

    cur = "C:/a/b";
    cur, name = path::split(cur);
    check_eq("walk C:/1 d", cur, "C:/a");
    check_eq("walk C:/1 n", name, "b");
    cur, name = path::split(cur);
    check_eq("walk C:/2 d", cur, "C:/");
    check_eq("walk C:/2 n", name, "a");
    cur, name = path::split(cur);
    check_eq("walk C:/3 d", cur, "C:/");
    check_eq("walk C:/3 n", name, "");
}

fn test_ext() {
    // Empty and root-only paths.
    check_ext("", "");
    check_ext("/", "");
    check_ext("///", "");
    check_ext("\\", "");
    check_ext("C:", "");
    check_ext("C:/", "");
    check_ext("C:\\", "");

    // No extension.
    check_ext("file", "");
    check_ext("a/b", "");
    check_ext("dir.d/file", "");
    check_ext("dir.d/file/", "");
    check_ext("C:file", "");
    check_ext("C:/dir.d/file", "");

    // Regular and multi-dot extensions.
    check_ext("a.txt", ".txt");
    check_ext("a/b.txt", ".txt");
    check_ext("a/b.txt/", ".txt");
    check_ext("a/b.txt///", ".txt");
    check_ext("a\\b.txt\\", ".txt");
    check_ext("archive.tar.gz", ".gz");
    check_ext("a.b.c", ".c");
    check_ext("a..b", ".b");
    check_ext("a.", ".");
    check_ext("a/b.", ".");
    check_ext("C:file.rs", ".rs");
    check_ext("C:/dir/file.goose", ".goose");

    // Dotfiles and dot-only names.
    check_ext(".", "");
    check_ext("..", "");
    check_ext("...", "");
    check_ext("a/.", "");
    check_ext("a/..", "");
    check_ext(".gitignore", "");
    check_ext("a/.gitignore", "");
    check_ext("a/.gitignore/", "");
    check_ext("..hidden", "");
    check_ext(".a.b", ".b");
    check_ext("..a.b", ".b");
    check_ext(".a.", ".");
    check_ext("a/.env.local", ".local");
    check_ext("a/.env.local/", ".local");
}

fn test_join() {
    // Basic relative joining.
    check_join("a", "b", "a/b");
    check_join("a/b", "c/d", "a/b/c/d");

    // Non-cleaning guarantees: bytes of both parts are left untouched.
    check_join("a/link", "../b", "a/link/../b");
    check_join("dir", "a\\b.txt", "dir/a\\b.txt");
    check_join("a/./b", "./c/../d", "a/./b/./c/../d");
    check_join("a//b", "c//d", "a//b/c//d");
    check_join("a\\b", "c\\d", "a\\b/c\\d");

    // Trailing separators on `a` are not duplicated.
    check_join("a/", "b", "a/b");
    check_join("a//", "b", "a//b");
    check_join("a\\", "b", "a\\b");
    check_join("/", "b", "/b");
    check_join("\\", "b", "\\b");
    check_join("C:/", "b", "C:/b");
    check_join("C:\\", "b", "C:\\b");
    check_join("C:", "b", "C:/b");

    // Empty paths.
    check_join("", "", "");
    check_join("", "b", "b");
    check_join("", "/b", "/b");
    check_join("", "C:/b", "C:/b");
    check_join("a", "", "a/");
    check_join("a/", "", "a/");
    check_join("a\\", "", "a\\");
    check_join("/", "", "/");
    check_join("C:/", "", "C:/");
    check_join("C:", "", "C:/");

    // Rooted `b` replaces `a`.
    check_join("a/b", "/c", "/c");
    check_join("/a/b", "/", "/");
    check_join("a/b", "\\c\\d", "\\c\\d");
    check_join("a/b", "C:", "C:");
    check_join("a/b", "C:rel", "C:rel");
    check_join("a/b", "C:/x/y", "C:/x/y");
    check_join("C:/a", "D:\\b", "D:\\b");
    check_join("C:/a", "/b", "/b");

    // Non-drive colon prefixes are relative and do not replace `a`.
    check_join("a", "1:b", "a/1:b");
    check_join("a", "1:/b", "a/1:/b");
    check_join("a", "ä:/b", "a/ä:/b");

    // Appending multiple joins to the same builder preserves existing bytes.
    var multi: u8[>..] = [];
    multi.append("first=");
    path::join(multi, "a/link", "../b");
    multi.append(";second=");
    path::join(multi, "ignored", "/abs/file.txt");
    check_eq("multi join", multi, "first=a/link/../b;second=/abs/file.txt");
}

fn test_utf8_and_raw_bytes() {
    // UTF-8 names and extensions.
    check_split("données/café/résumé.pdf", "données/café", "résumé.pdf");
    check_ext("données/café/résumé.pdf", ".pdf");
    check_ext("dir/ファイル.テスト", ".テスト");
    check_join("données", "café/résumé.pdf", "données/café/résumé.pdf");

    // Mutable dynamic array input.
    var dyn_path: u8[>..] = [];
    dyn_path.append("C:\\work\\project\\README.tar.gz");
    let d, n = path::split(dyn_path);
    check_eq("mut split dir", d, "C:\\work\\project");
    check_eq("mut split name", n, "README.tar.gz");
    check_eq("mut ext", path::ext(dyn_path), ".gz");

    // Embedded NUL bytes and non-UTF-8 bytes pass through untouched.
    let nul_path: u8[9] = ['a', 0, 'b', '/', 'c', 0, '.', 't', 'x'];
    let nul_dir:  u8[3] = ['a', 0, 'b'];
    let nul_name: u8[5] = ['c', 0, '.', 't', 'x'];
    let nd, nn = path::split(nul_path);
    check_eq("nul dir", nd, nul_dir);
    check_eq("nul name", nn, nul_name);
    check_eq("nul ext", path::ext(nul_path), ".tx");
    var nj: u8[>..] = [];
    path::join(nj, nul_dir, nul_name);
    check_eq("nul join", nj, nul_path);

    let bad_utf8: u8[8] = [0x80, 0xff, '/', 0xfe, '.', 0xc0, 0xaf, '/'];
    let bad_dir:  u8[2] = [0x80, 0xff];
    let bad_name: u8[4] = [0xfe, '.', 0xc0, 0xaf];
    let bad_ext:  u8[3] = ['.', 0xc0, 0xaf];
    let bd, bn = path::split(bad_utf8);
    check_eq("bad utf8 dir", bd, bad_dir);
    check_eq("bad utf8 name", bn, bad_name);
    check_eq("bad utf8 ext", path::ext(bad_utf8), bad_ext);
    var bj: u8[>..] = [];
    path::join(bj, bad_dir, bad_name);
    check_eq("bad utf8 join", bj, bad_utf8[..7]);
}

fn test_is_abs() {
    check_is_abs("", false);
    check_is_abs(".", false);
    check_is_abs("..", false);
    check_is_abs("a", false);
    check_is_abs("a/b", false);
    check_is_abs("./a", false);
    check_is_abs("../a", false);
    check_is_abs("/", true);
    check_is_abs("/a", true);
    check_is_abs("///a", true);
    check_is_abs("\\", true);
    check_is_abs("\\a\\b", true);
    check_is_abs("//server/share", true);
    check_is_abs("C:", false);
    check_is_abs("C:a", false);
    check_is_abs("C:a/b", false);
    check_is_abs("c:..\\a", false);
    check_is_abs("C:/", true);
    check_is_abs("C:\\", true);
    check_is_abs("C:/a", true);
    check_is_abs("z:\\dir\\file.txt", true);
    check_is_abs("1:/a", false);
    check_is_abs("ä:/a", false);
}

fn test_normalize() {
    // Empty and dot-only paths.
    check_normalize("", ".");
    check_normalize(".", ".");
    check_normalize("./", ".");
    check_normalize("././.", ".");
    check_normalize("a/..", ".");
    check_normalize("a/b/../..", ".");
    check_normalize("..", "..");
    check_normalize("../..", "../..");
    check_normalize("../a/..", "..");
    check_normalize("a/../../b", "../b");
    check_normalize("../../a/../b", "../../b");

    // Separators collapse and backslashes become slashes.
    check_normalize("a/b/c", "a/b/c");
    check_normalize("a//b///c/", "a/b/c");
    check_normalize("a\\b\\c", "a/b/c");
    check_normalize("a/b\\c/d", "a/b/c/d");
    check_normalize("./a/./b/.", "a/b");
    check_normalize("a/./b/../c", "a/c");
    check_normalize("a/b/../../c", "c");
    check_normalize(".gitignore", ".gitignore");
    check_normalize("a/.hidden/../b", "a/b");
    check_normalize(".../a", ".../a");
    check_normalize("a/.../..", "a");

    // Roots stay, and `..` cannot climb above them.
    check_normalize("/", "/");
    check_normalize("///", "/");
    check_normalize("\\", "/");
    check_normalize("/a/b", "/a/b");
    check_normalize("/a//b/", "/a/b");
    check_normalize("/a/../b", "/b");
    check_normalize("/../a", "/a");
    check_normalize("/../../..", "/");
    check_normalize("//server/share", "/server/share");
    check_normalize("\\a\\..\\b", "/b");

    // Windows drives, absolute and drive-relative.
    check_normalize("C:", "C:");
    check_normalize("C:.", "C:");
    check_normalize("C:a", "C:a");
    check_normalize("C:a/b", "C:a/b");
    check_normalize("C:a\\b", "C:a/b");
    check_normalize("C:a/..", "C:");
    check_normalize("C:../a", "C:../a");
    check_normalize("C:a/../../b", "C:../b");
    check_normalize("C:/", "C:/");
    check_normalize("C:\\", "C:/");
    check_normalize("C:/a/b", "C:/a/b");
    check_normalize("C:\\a\\..\\b", "C:/b");
    check_normalize("C:/../a", "C:/a");
    check_normalize("c:/A/./B", "c:/A/B");
    check_normalize("1:/a/../b", "1:/b");

    // UTF-8 names pass through.
    check_normalize("données/./café/../résumé.pdf", "données/résumé.pdf");
}

fn test_absolute() {
    // Relative paths join onto cwd, then normalize.
    check_absolute("/home/nathan/project", "src/main.goose",
        "/home/nathan/project/src/main.goose");
    check_absolute("/home/nathan/project", "./src/../README.md",
        "/home/nathan/project/README.md");
    check_absolute("/home/nathan/project", "../other/file.txt",
        "/home/nathan/other/file.txt");
    check_absolute("/home/nathan/project/", "a//b", "/home/nathan/project/a/b");
    check_absolute("/", "a", "/a");
    check_absolute("/a/b", "", "/a/b");
    check_absolute("/a/b", ".", "/a/b");
    check_absolute("/a/b", "..", "/a");
    check_absolute("/a", "../../b", "/b");

    // An absolute path ignores cwd but is still normalized, so the
    // same file reached two ways keys alike.
    check_absolute("/home/nathan/project", "/etc/../etc/hosts", "/etc/hosts");
    check_absolute("relative/cwd", "/a/./b", "/a/b");
    check_absolute("", "/a/b/", "/a/b");

    // Windows drives.
    check_absolute("C:/work/project", "src\\main.goose",
        "C:/work/project/src/main.goose");
    check_absolute("C:/work/project", "D:\\other\\file.txt", "D:/other/file.txt");
    check_absolute("C:/work/project", "C:notes.txt", "C:/work/project/notes.txt");
    check_absolute("c:/work/project", "C:../notes.txt", "c:/work/notes.txt");
    check_absolute("C:/work/project", "D:notes.txt", "D:notes.txt");

    // A relative or empty cwd cannot make a path absolute.
    check_absolute("", "a/./b", "a/b");
    check_absolute("work/project", "../file.txt", "work/file.txt");
    check_absolute("", "", ".");

    // The same file through different spellings gives one key.
    var key1: u8[>..] = [];
    var key2: u8[>..] = [];
    path::absolute(key1, "/home/nathan/project", "src/../src/main.goose");
    path::absolute(key2, "/home/nathan", "project/./src/main.goose");
    check_eq("absolute key", key1, key2);
}

fn main() {
    test_split();
    test_ext();
    test_join();
    test_is_abs();
    test_normalize();
    test_absolute();
    test_utf8_and_raw_bytes();
    print("ok");
}

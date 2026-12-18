// File paths. is_absolute tells a root from a name relative to the working
// directory. join puts two parts together and leaves `.`, `..` and `\` as
// written. normalize gives one spelling for one place, without reading the
// filesystem. Two spellings of the same file then share one key.
//
// Build and run (from this directory):
//   goose 39_path.goose

import path;

fn file_key(cwd: const u8[:], p: const u8[:]) -> u8[>..] {
    if path::is_absolute(p) { return path::normalize(p); }
    let joined = path::join(cwd, p);
    return path::normalize(joined);
}

fn main() {
    print("abs /a ", path::is_absolute("/a"));
    print("abs a ", path::is_absolute("a"));
    print("abs C:/a ", path::is_absolute("C:/a"));
    print("abs C:a ", path::is_absolute("C:a"));
    print("abs \\\\server\\share ", path::is_absolute("\\\\server\\share"));

    print("join ", path::join("assets/levels", "e1m1.wad"));
    print("join ", path::join("a/link", "../b"));
    print("norm ", path::normalize("a/link/../b"));
    print("norm ", path::normalize("a/./b/../c"));
    print("norm ", path::normalize("C:\\a\\..\\b"));
    print("drive ", path::join("C:/work", "C:notes.txt"));
    print("unc ", path::normalize("\\\\server\\share\\a\\..\\b"));

    let from_root = file_key("/proj", "src/../src/main.goose");
    let from_src = file_key("/proj/src", "./main.goose");
    print("key ", from_root);
    print("key ", from_src);
    print("same ", from_root == from_src);
}

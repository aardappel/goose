// A directory tree held in one array of bytes. An entry holds its own
// sub-entries in an array, so a directory is followed by everything in it
// and there are no links and no pool: the whole tree is one variable-size
// value, which can be copied, compared, printed and saved as it is.
//
// The functions that build it are recursive, and each returns a growable
// array it pushes to. That array is built where the caller wants it, which
// for a sub-directory is inside the entry being pushed one level up, so
// nothing is ever moved or copied into place.
//
// Run:
//   goose 36_nested_tree.goose

import std;

struct Entry {
    size: i64,                    // of a directory, all the files under it
    name: u8[varint],
    sub:  Entry[varint],
}

// A listing, indented by two spaces a level. A file has a size.
let listing = """
goose
  README.md 5200
  build
    goose.exe 2400000
    obj
      ast.obj 91000
      main.obj 310000
  src
    ast.h 48000
    main.cpp 7100
    runtime
      stacks.h 22000
  test
    expected
      a.out 12
    a.goose 340
""";

// --- building ----------------------------------------------------------

// The entries of a listing, or none and the line that is wrong.
fn parse(text: u8[:]) -> Entry[>..], i64 {
    var pos = 0;
    var line = 1;

    fn indent() -> i64 {
        var n = 0;
        while pos + n < text.len && text[pos + n] == ' ' { n++; }
        return n;
    }

    fn word() -> u8[:] {
        let start = pos;
        while pos < text.len && text[pos] != ' ' && text[pos] != '\n' { pos++; }
        return text[start..pos];
    }

    // All the entries at one level. The recursive call is in the middle of
    // the entry it is for: its result becomes the field `sub`.
    recursive fn level(depth: i64) -> Entry[>..] {
        var out: Entry[>..] = [];
        while pos < text.len && indent() == depth * 2 {
            pos += depth * 2;
            let name = word();
            var size = 0;
            if pos < text.len && text[pos] == ' ' {
                pos++;
                let n, ok = parse_int(word());
                // Leaves every level at once, and the half-built tree with them.
                guard ok else { return [], line from parse; }
                size = n;
            }
            pos++;
            line++;
            let e = out.push(Entry { size: size, name: name, sub: level(depth + 1) });
            // A fixed-size field can be filled in once the children are there.
            for s in e.sub { e.size += s.size; }
        }
        return out;
    }

    let tree = level(0);
    if pos < text.len { return [], line; }
    return tree, 0;
}

// The tree without the entries of some name: a kept entry is built again
// around its kept children.
recursive fn without(from: Entry[:], name: u8[:]) -> Entry[>..] {
    var out: Entry[>..] = [];
    for e in from {
        if e.name == name { continue; }
        let kept = out.push(Entry { size: e.size, name: copy(e.name), sub: without(e.sub, name) });
        if e.sub.len > 0 {
            kept.size = 0;
            for s in kept.sub { kept.size += s.size; }
        }
    }
    return out;
}

// --- reading -----------------------------------------------------------

recursive fn show(entries: Entry[:], depth: i64) {
    for e in entries {
        print("            "[..depth * 2], e.name, if e.sub.len > 0 { "/ " } else { " " }, e.size);
        show(e.sub, depth + 1);
    }
}

// Follows a path. Going past an entry that does not match takes the same time
// however much is in it, since `sub` is stored with its size.
recursive fn lookup(entries: Entry[:], path: u8[:]) -> const Entry&? {
    let slash = find(path, "/");
    let first = if slash < 0 { path } else { path[..slash] };
    for e in entries {
        if e.name == first {
            if slash < 0 { return e; }
            return lookup(e.sub, path[slash + 1..]);
        }
    }
    return null;
}

fn main() {
    let tree, bad = parse(listing);
    assert(bad == 0);
    show(tree[..], 0);

    for path in ["goose/src/runtime/stacks.h", "goose/test", "goose/src/lexer.h"] {
        let e = lookup(tree[..], path);
        if e != null { print(path, ": ", e.size); } else { print(path, ": not found"); }
    }

    print("without build:");
    let clean = without(tree[..], "build");
    show(clean[..], 0);

    // The tree is its own file format.
    let image = clean.to_bytes();
    let back, ok = from_bytes<Entry[>..]>(image);
    print(image.len, " bytes, read back: ", ok && back == clean);

    let none, line = parse("a\n  b 12\n  c twelve\n");
    print("error on line ", line, ", ", none.len, " entries");
}

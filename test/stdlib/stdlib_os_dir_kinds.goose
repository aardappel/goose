// stdlib/os.goose's list_dir_kinds: the listing of list_dir with 'd' (a
// directory, a link to one included) or 'f' (anything else) before each name,
// sorted bytewise by name, from one directory read.
import os;

fn at(dir: const u8[:], name: const u8[:]) -> u8[>..] { str(dir, "/", name) }

fn clear(dir: const u8[:]) {
    var names: u8[>..] = [];
    if !list_dir(dir, names) { return; }
    each_split(names, '\n') {
        if it.len > 0 {
            let p = at(dir, it);
            if is_dir(p) { delete_dir(p); } else { delete_file(p); }
        }
    };
    delete_dir(dir);
}

fn main() {
    let dir = "gs_os_kinds_tmp";
    clear(dir);
    make_dir(dir);
    var names: u8[>..] = [];
    print(list_dir_kinds(dir, names), " [", names, "]");               // true []

    write_file(at(dir, "a.txt"), "apple");
    write_file(at(dir, "Z.txt"), "zebra");
    write_file(at(dir, "ωmega-日本-🐟.txt"), "fish");
    make_dir(at(dir, "sub"));
    make_dir(at(dir, "b"));
    list_dir_kinds(dir, names);
    write_stdout(names);                                               // fZ.txt fa.txt db dsub fωmega-日本-🐟.txt

    // The same names, in the same order, as list_dir.
    var plain: u8[>..] = [];
    list_dir(dir, plain);
    var stripped: u8[>..] = [];
    each_split(names, '\n') { if it.len > 0 { stripped.append(it[1..]); stripped.append("\n"); } };
    print(stripped == plain);                                          // true

    // Every kind agrees with is_dir.
    var agree = true;
    each_split(names, '\n') {
        if it.len > 0 && (it[0] == 'd') != is_dir(at(dir, it[1..])) { agree = false; }
    };
    print(agree);                                                      // true

    // A listing appends; a failure leaves the builder as it was.
    var kept: u8[>..] = [];
    format(kept, "kept");
    print(list_dir_kinds(at(dir, "missing"), kept), " ", list_dir_kinds(at(dir, "a.txt"), kept), " ",
          list_dir_kinds("", kept), " ", kept);                        // false false false kept
    clear(dir);
}

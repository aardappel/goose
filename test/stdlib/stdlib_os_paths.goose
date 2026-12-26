// stdlib/os.goose's paths: list_sep splits a list such as PATH's with drive
// letters whole, and temp_dir and home_dir name directories with no trailing
// separator, whatever the platform; the output is the same on each.
import os;

fn main() {
    // Windows' list separator where the temporary directory is written as
    // Windows writes it (a drive or a share, never a leading '/').
    let win = list_sep() == ';';
    let t = temp_dir();
    print(win || list_sep() == ':', " ", win == (t[0] != '/'));                 // true true

    let paths = if win { split("C:\\x;D:\\y", list_sep()) } else { split("/x:/y", list_sep()) };
    print(paths.len, " ", paths[0] == (if win { "C:\\x" } else { "/x" }));         // 2 true

    let last = t[t.len - 1];
    print(t.len > 0, " ", is_dir(t), " ", (last != '/' && last != '\\') || t.len <= 3);   // true true true
    var b: u8[>..] = [];
    b.append("x");
    print(temp_dir(b), " ", b.len == t.len + 1);                                 // true true
    var h: u8[>..] = [];
    print(home_dir(h) == (h.len > 0));                                           // true
}

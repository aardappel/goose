// stdlib/os.goose's paths: path_sep and list_sep agree (Windows' pair or the
// other platforms'), split_list splits at list_sep and keeps drive letters
// whole, and temp_dir and home_dir name directories with no trailing
// separator, whatever the platform; the output is the same on each.
import os;

fn main() {
    let win = path_sep() == '\\';
    print(win == (list_sep() == ';'), " ", path_sep() == '/' || win);           // true true

    // A list written with the platform's separator splits back into its entries.
    let sep = list_sep();
    var list: u8[>..] = [];
    list.append("a");
    list.push(sep);
    list.push(sep);
    list.append("b c");
    let parts = split_list(list);
    print(parts.len, " [", parts[0], "] [", parts[1], "] [", parts[2], "]");    // 3 [a] [] [b c]
    print(split_list("").len, " ", split_list("one").len);                       // 0 1
    let paths = if win { split_list("C:\\x;D:\\y") } else { split_list("/x:/y") };
    print(paths.len, " ", paths[0] == (if win { "C:\\x" } else { "/x" }));         // 2 true

    let t = temp_dir();
    let last = t[t.len - 1];
    print(t.len > 0, " ", is_dir(t), " ", (last != '/' && last != '\\') || t.len <= 3);   // true true true
    var b: u8[>..] = [];
    b.append("x");
    print(temp_dir(b), " ", b.len == t.len + 1);                                 // true true
    var h: u8[>..] = [];
    print(home_dir(h) == (h.len > 0));                                           // true
}

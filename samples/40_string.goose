// The string module: emptiness and whitespace, search over slices of the
// input, and replace when the text has to be rebuilt.
//
// Build and run (from this directory):
//   goose -o string.c 36_string.goose && cl string.c && string

import std;
import string;

fn main() {
    let raw = "  \tname = Goose\n";
    if string::is_blank(raw) {
        print("blank");
        return;
    }
    let line = string::trim(raw);
    let key, value, ok = split_once(line, " = ");
    print(string::is_empty(key), " ", ok);
    print(key, " -> ", value);
    print(string::starts_with(value, "Goo"), " ", string::ends_with(value, "se"),
          " ", string::contains(value, "oo"));
    print(string::replace(line, "Goose", "world"));
    print(string::is_empty(""), " ", string::is_blank(" \t\r\n"));
}

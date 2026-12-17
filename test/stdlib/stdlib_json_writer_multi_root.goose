// Writing a second root value aborts.
import json;

fn main() {
    var out: u8[>..] = [];
    var w = json::Writer { out: out, .. };
    w.write_int(1);
    w.write_int(2);
}

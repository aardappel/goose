// Writing an object key outside an object aborts.
import json;

fn main() {
    var out: u8[>..] = [];
    var w = json::Writer { out: out, .. };
    w.write_array() { w.write_key("k"); };
}

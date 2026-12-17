// Writing two keys in a row without an intervening value aborts.
import json;

fn main() {
    var out: u8[>..] = [];
    var w = json::Writer { out: out, .. };
    w.write_object() {
        w.write_key("a");
        w.write_key("b");
    };
}

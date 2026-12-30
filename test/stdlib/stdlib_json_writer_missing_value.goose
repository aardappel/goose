// Closing an object after write_key without writing its value aborts.
import json;

fn main() {
    var out: u8[>..] = [];
    var w = json::Writer { out: out, .. };
    w.write_object() { w.write_key("a"); };
}

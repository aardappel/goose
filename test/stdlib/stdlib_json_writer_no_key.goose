// Writing a value inside an object without a preceding write_key aborts.
import json;

fn main() {
    var out: u8[>..] = [];
    var w = json::Writer { out: out, .. };
    w.write_object() { w.write_int(1); };
}

// Writing an object key inside an array aborts.
import json;

fn main() {
    var out: u8[>..] = [];
    var w = json::writer(out);
    w.begin_array();
    w.write_key("k");
}

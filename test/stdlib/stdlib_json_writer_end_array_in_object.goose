// Closing an object with end_array aborts.
import json;

fn main() {
    var out: u8[>..] = [];
    var w = json::writer(out);
    w.begin_object();
    w.end_array();
}

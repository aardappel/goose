// Closing an array with end_object aborts.
import json;

fn main() {
    var out: u8[>..] = [];
    var w = json::writer(out);
    w.begin_array();
    w.end_object();
}

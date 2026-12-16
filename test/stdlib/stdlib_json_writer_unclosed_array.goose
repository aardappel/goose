// Calling finish with an unclosed array aborts.
import json;

fn main() {
    var out: u8[>..] = [];
    var w = json::writer(out);
    w.begin_array();
    w.finish();
}

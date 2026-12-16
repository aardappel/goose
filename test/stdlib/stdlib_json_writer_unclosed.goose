// Calling finish with an open container aborts.
import json;

fn main() {
    var out: u8[>..] = [];
    var w = json::writer(out);
    w.begin_object();
    w.finish();
}

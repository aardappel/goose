// Calling finish before writing any root value aborts.
import json;

fn main() {
    var out: u8[>..] = [];
    var w = json::writer(out);
    w.finish();
}

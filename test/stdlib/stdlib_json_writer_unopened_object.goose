// Closing an object when no container is open aborts.
import json;

fn main() {
    var out: u8[>..] = [];
    var w = json::writer(out);
    w.end_object();
}

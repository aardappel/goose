// Closing an object after write_key without writing its value aborts.
import json;

fn main() {
    var out: u8[>..] = [];
    var w = json::writer(out);
    w.begin_object();
    w.write_key("a");
    w.end_object();
}

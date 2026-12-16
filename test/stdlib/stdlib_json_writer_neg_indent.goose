// Negative indentation aborts in json::writer, matching format_node.
import json;

fn main() {
    var out: u8[>..] = [];
    var w = json::writer(out, -1);
    w.write_null();
}

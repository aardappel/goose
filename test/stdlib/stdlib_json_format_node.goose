// runtime-debug: append one parsed value, not its siblings or its key.
import json;

fn compact(text: u8[:]) -> u8[>..] {
    var doc:     json::Node[>..] = [];
    var decoded: u8[>..]         = [];
    let root, err = json::parse(text, doc, decoded);
    guard root else { abort(err); }
    var out: u8[>..] = [];
    json::format_node(out, root);
    return out;
}

fn main() {
    let text = """
        {"x":[ {}, [], {"":"\n","dup":true,"dup":false}, null ], "y":42, "z":[1]}
        """;
    var doc:     json::Node[>..] = [];
    var decoded: u8[>..]         = [];
    let root, err = json::parse(text, doc, decoded);
    guard root else { abort(err); }
    let x = json::member(root, "x");
    let y = json::member(root, "y");
    guard x && y else { abort("missing members"); }
    var out: u8[>..] = [];
    out.append("x = ");
    json::format_node(out, x);
    out.append("; y = ");
    json::format_node(out, y, true);
    assert(out == "x = [{},[],{\"\":\"\\n\",\"dup\":true,\"dup\":false},null]; y = 42");

    out.clear();
    json::format_node(out, x, true);
    assert(out == "[\n  {},\n  [],\n  {\n    \"\": \"\\n\",\n    \"dup\": true,\n    \"dup\": false\n  },\n  null\n]");
    assert(compact(out) == "[{},[],{\"\":\"\\n\",\"dup\":true,\"dup\":false},null]");
    out.clear();
    json::format_node(out, root);
    assert(out == "{\"x\":[{},[],{\"\":\"\\n\",\"dup\":true,\"dup\":false},null],\"y\":42,\"z\":[1]}");

    // Preserve every digit of an integer and use format_number for floats.
    let limits = "[-9223372036854775808,9223372036854775807,9007199254740993,-0.0,5e-324,1.5e300]";
    assert(compact(limits) == limits);
    assert(compact("[1e999,-1e999,1.00]") == "[null,null,1.0]");
    assert(compact("true") == "true" && compact("null") == "null");

    // Both names and values: escaped control bytes, quotes, backslashes,
    // a surrogate pair, a lone high surrogate and a lone low one.
    let escapes = """
        {"a\"\\\u0000":"\u00e9\ud83d\ude00","e\ud800!":"\n\udfff\""}
        """;
    let expect = "{\"a\\\"\\\\\\u0000\":\"\xc3\xa9\xf0\x9f\x98\x80\",\"e\\ud800!\":\"\\n\\udfff\\\"\"}";
    assert(compact(escapes) == expect);
    assert(compact(expect) == expect);

    // A recursive traversal would exhaust the native stack.
    var deep: u8[>..] = [];
    for i in 20000 { deep.append("[{\"k\":"); }
    deep.append("0");
    for i in 20000 { deep.append("}]"); }
    assert(compact(deep) == deep);
    print("json: compact and indented subtrees passed");
}

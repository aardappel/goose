// runtime-debug: RFC 6901 string pointers over json::parse's document tree.
import std;
import json;

fn expect(root: json::Node?, path: const u8[:], want: i64) {
    let v, ok = json::as_i64(json::pointer(root, path));
    if !ok || v != want { abort(str("wrong result for ", path)); }
}

fn main() {
    let text = """
        {"items": [{"a\/b": {"~": 7}}, [0,1,2,3,4,5,6,7,8,9,10], null],
         "": {"": 1}, "tail": {"": 2}, "01": 3, "-": 4, "~1": 5, "/": 6,
         "a~/b": 8, "a%2Fb": 9, "a\u0000b": 10, "q\"\\": 11,
         "\u00e9": 12, "e\u0301": 13, "\ud83d\ude00": 14,
         "dup": 15, "d\u0075p": 16, "\u007e/": 17, "~\/": 18,
         "~2": 19, "~": 20, "path": "\/items/0/a~1b/~0", "empty": [], "obj": {}}
        """;
    var doc:     json::Node[>..] = [];
    var decoded: u8[>..]         = [];
    let root, err = json::parse(text, doc, decoded);
    guard root else { abort(err); }
    let same = json::pointer(root, "");
    guard same else { abort("missing root"); }
    assert(same .== root);
    assert(json::pointer(null, "") == null);
    assert(json::pointer(null, "/foo") == null);

    // Empty tokens are keys. Index syntax applies only inside arrays.
    expect(json::pointer(root, "/"), "/", 1);
    expect(root, "//", 1);
    expect(root, "/tail/", 2);
    expect(root, "/01", 3);
    expect(root, "/-", 4);
    expect(root, "/items/1/0", 0);
    expect(root, "/items/1/10", 10);
    let nil = json::pointer(root, "/items/2");
    guard nil else { abort("JSON null is a value"); }
    match nil.val { Null => {}, _ => { abort("expected JSON null"); }, }

    // Keys are decoded by parse. A path read from JSON is decoded too.
    let path, ok = json::as_string(json::member(root, "path"));
    assert(ok);
    expect(root, path, 7);
    expect(root, "/~01", 5);
    expect(root, "/~1", 6);
    expect(root, "/a~0~1b", 8);
    expect(root, "/a%2Fb", 9);
    expect(root, "/a\x00b", 10);
    expect(root, "/q\"\\", 11);
    expect(root, "/é", 12);
    expect(root, "/e\xcc\x81", 13);
    expect(root, "/😀", 14);
    expect(root, "/~02", 19);
    expect(root, "/~0", 20);

    // Only the requested name must be unique. member still takes the first.
    let first, found = json::as_i64(json::member(root, "dup"));
    assert(found && first == 15);
    for bad in ["items", "#/items", "/Items", "/dup", "/~0~1", "/~", "/~2", "/items/0/a~1b/~",
                "/missing", "/obj/", "/empty/0", "/items/2/", "/items/3",
                "/items/1/", "/items/1/-", "/items/1/+1", "/items/1/-0", "/items/1/00",
                "/items/1/01", "/items/1/1 ", "/items/1/1a", "/items/1/11", "/items/1/0/0",
                "/items/1/9223372036854775807", "/items/1/9223372036854775808",
                "/items/1/18446744073709551616", "/items/1/99999999999999999999999"] {
        if json::pointer(root, bad) { abort(str("unexpected match for ", bad)); }
    }

    // No recursion or scratch space proportional to the depth.
    var deep:  u8[>..] = [];
    var steps: u8[>..] = [];
    for i in 20000 { deep.push('['); steps.append("/0"); }
    deep.push('7');
    for i in 20000 { deep.push(']'); }
    var nodes:   json::Node[>..] = [];
    var scratch: u8[>..]         = [];
    let nested, error = json::parse(deep, nodes, scratch);
    guard nested else { abort(error); }
    expect(nested, steps, 7);
    print("JSON pointers ok");
}

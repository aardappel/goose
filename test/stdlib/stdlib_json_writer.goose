// runtime-debug: streaming json::Writer for compact and indented RFC 8259 JSON.
import std;
import json;

recursive fn emit_node(w: json::Writer&, n: json::Node&) {
    match n.val {
        Null => { w.write_null(); },
        Bool b => { w.write_bool(b.v); },
        Int i => { w.write_int(i.v); },
        Num x => { w.write_number(x.v); },
        Str s => { w.write_string(s.s); },
        Arr => {
            w.write_array() {
                n.each() { c => emit_node(w, c); };
            };
        },
        Obj => {
            w.write_object() {
                n.each() { c =>
                    w.write_key(c.key);
                    emit_node(w, c);
                };
            };
        },
    }
}

fn emit_point(w: json::Writer&, x: f64, y: f64) {
    w.write_object() {
        w.write_key("x");
        w.write_number(x);
        w.write_key("y");
        w.write_number(y);
    };
}

fn check_format_node_parity(sample: const u8[:]) {
    var doc:     json::Node[>..] = [];
    var decoded: u8[>..]         = [];
    let root, err = json::parse(sample, doc, decoded);
    guard root else { abort(err); }
    for ind in [0, 1, 2, 4] {
        var expected: u8[>..] = [];
        json::format_node(expected, root, ind);
        var actual: u8[>..] = [];
        var w = json::Writer { out: actual, indent: ind, .. };
        emit_node(w, root);
        assert(actual == expected);
    }
}

fn main() {
    // Root scalars and empty containers in compact and indented modes (no trailing newline).
    var out: u8[>..] = [];
    for ind in [0, 2] {
        out.clear();
        var w1 = json::Writer { out: out, indent: ind, .. };
        w1.write_null();
        assert(out == "null");

        out.clear();
        var w2 = json::Writer { out: out, indent: ind, .. };
        w2.write_bool(true);
        assert(out == "true");

        out.clear();
        var w3 = json::Writer { out: out, indent: ind, .. };
        w3.write_bool(false);
        assert(out == "false");

        out.clear();
        var w4 = json::Writer { out: out, indent: ind, .. };
        w4.write_int(-9223372036854775807 - 1);
        assert(out == "-9223372036854775808");

        out.clear();
        var w5 = json::Writer { out: out, indent: ind, .. };
        w5.write_int(9223372036854775807);
        assert(out == "9223372036854775807");

        out.clear();
        var w6 = json::Writer { out: out, indent: ind, .. };
        w6.write_number(-0.0);
        assert(out == "-0.0");

        out.clear();
        var w7 = json::Writer { out: out, indent: ind, .. };
        w7.write_number(0.0 / 0.0);
        assert(out == "null");

        out.clear();
        var w8 = json::Writer { out: out, indent: ind, .. };
        w8.write_string("hi\"\\\n\r\t\x00\x08\x0c\x1f caf\xc3\xa9");
        assert(out == "\"hi\\\"\\\\\\n\\r\\t\\u0000\\b\\f\\u001f caf\xc3\xa9\"");

        // Empty containers stay on one line even with indent > 0.
        out.clear();
        var w9 = json::Writer { out: out, indent: ind, .. };
        w9.write_object() {};
        assert(out == "{}");

        out.clear();
        var w10 = json::Writer { out: out, indent: ind, .. };
        w10.write_array() {};
        assert(out == "[]");
    }

    // Preserving existing output prefix and reusing the buffer across writers.
    out.clear();
    out.append("a=");
    var wa = json::Writer { out: out, .. };
    wa.write_array() {
        wa.write_int(1);
        wa.write_int(2);
    };
    out.append("; b=");
    var wb = json::Writer { out: out, indent: 2, .. };
    wb.write_object() {
        wb.write_key("ok");
        wb.write_bool(true);
    };
    assert(out == "a=[1,2]; b={\n  \"ok\": true\n}");

    // Block helpers (UFCS and namespace-qualified), helper functions taking
    // Writer&, number edge cases (NaN, +-Inf, subnormals, large integers),
    // and live u8[:] views across nested containers.
    var dyn_key: u8[>..] = [];
    dyn_key.append("dyn\tkey");
    let view = dyn_key[..];
    var lim: u8[..16] = [];
    lim.append("limited");
    let fix: u8[3] = ['a', 'b', 'c'];

    out.clear();
    var w = json::Writer { out: out, indent: 2, .. };
    json::write_object(w) {
        w.write_key("empty_obj");
        w.write_object() {};
        w.write_key("empty_arr");
        w.write_array() {};
        w.write_key(view);
        w.write_string(lim);
        w.write_key("fix");
        w.write_string(fix);
        w.write_key("nums");
        json::write_array(w) {
            w.write_int(-9223372036854775807 - 1);
            w.write_int(9223372036854775807);
            w.write_int(9007199254740993);
            w.write_number(-0.0);
            w.write_number(5e-324);
            w.write_number(1.5e300);
            w.write_number(1.0 / 0.0);
            w.write_number(-1.0 / 0.0);
            w.write_number(0.0 / 0.0);
        };
        w.write_key("pts");
        w.write_array() {
            emit_point(w, 0.5, -2.25);
            w.write_null();
        };
        w.write_key("dup");
        w.write_bool(true);
        w.write_key("dup");
        w.write_bool(false);
    };
    assert(view == "dyn\tkey");

    let expected_pretty = """
        {
          "empty_obj": {},
          "empty_arr": [],
          "dyn\tkey": "limited",
          "fix": "abc",
          "nums": [
            -9223372036854775808,
            9223372036854775807,
            9007199254740993,
            -0.0,
            5e-324,
            1.5e300,
            null,
            null,
            null
          ],
          "pts": [
            {
              "x": 0.5,
              "y": -2.25
            },
            null
          ],
          "dup": true,
          "dup": false
        }
        """;
    assert(out == expected_pretty);

    // Round-trip through json::Reader and through json::parse + format_node.
    var r = json::reader(out);
    var scratch: u8[>..] = [];
    var seen_keys = 0;
    var dup_count = 0;
    var pt_x = 0.0;
    var pt_y = 0.0;
    r.each_member() { k =>
        seen_keys++;
        if k == "fix" {
            assert(r.read_string(scratch) == "abc");
        } else if k == "dup" {
            let b = r.read_bool();
            assert(b == (dup_count == 0));
            dup_count++;
        } else if k == "pts" {
            var idx = 0;
            r.each_element() {
                if idx == 0 {
                    r.each_member() { pk =>
                        if pk == "x" { pt_x = r.read_number(); }
                        else if pk == "y" { pt_y = r.read_number(); }
                        else { r.skip(); }
                    };
                } else {
                    assert(r.peek() == 'n');
                    r.skip();
                }
                idx++;
            };
            assert(idx == 2);
        } else {
            r.skip();
        }
    };
    assert(r.finish());
    assert(seen_keys == 8 && dup_count == 2 && pt_x == 0.5 && pt_y == -2.25);

    // Byte-for-byte parity with format_node across indent = 0, 1, 2, 4.
    check_format_node_parity(out);
    check_format_node_parity("""
        {"x":[ {}, [], {"":"\n","dup":true,"dup":false}, null ], "y":42, "z":[1], "u":"\u00e9\ud83d\ude00\u007f"}
        """);
    check_format_node_parity("[1, \"a\\\"\\\\\\u0000\\b\\f\\n\\r\\t\", {}, [], true, false, null]");

    print("json: streaming writer passed");
}

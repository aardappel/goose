// lsp: fixture for test/lsp_protocol.py: an unknown field's fix is a field
// of the struct.
struct Point { x: i64, yy: i64 }

fn main() {
    let p = Point { x: 1, yy: 2 };
    print(p.y);
}

// lsp: error 7
// lsp: action 7 "Change to `yy`" -> "    print(p.yy);"

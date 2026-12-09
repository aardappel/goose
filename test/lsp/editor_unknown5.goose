// lsp: fixture for test/lsp_protocol.py: an unknown type's fix is a type
// the program declares.
struct Point { x: i64, y: i64 }

fn main() {
    let q: Pont = Point { x: 1, y: 2 };
    print(q.x);
}

// lsp: error 6
// lsp: action 6 "Change to `Point`" -> "    let q: Point = Point { x: 1, y: 2 };"

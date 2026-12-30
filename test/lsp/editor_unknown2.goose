// lsp: fixture for test/lsp_protocol.py: an unknown function's fix, and an
// unknown name nothing is near, which has none (editor_unknown3.goose).
struct Point { x: i64, y: i64 }

fn total(n: i64) -> i64 { n * 2 }

fn main() {
    print(totl(3));
}

// lsp: error 8
// lsp: action 8 "Change to `total`" -> "    print(total(3));"

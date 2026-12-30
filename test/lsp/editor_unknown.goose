// lsp: fixture for test/lsp_protocol.py: the quick fixes for a name the
// check does not know, each a declared name a few edits from it.
struct Point { x: i64, y: i64 }

fn total(n: i64) -> i64 { n * 2 }

fn main() {
    let count = 3;
    print(total(cont));
}

// lsp: error 9
// lsp: action 9 "Change to `count`" -> "    print(total(count));"

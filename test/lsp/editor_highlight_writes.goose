// lsp: fixture for test/lsp_protocol.py: highlights mark the declaration
// and the assignments as writes, the other uses as reads.
struct P { x: i64 }

fn main() {
    var x = 1;
    x = 2;
    x += 3;
    var p = P { x: x };
    p.x = 4;
    print(x == 6, p.x);
}

// lsp: highlight 6:9 5 3
// lsp: highlight 10:7 4 3

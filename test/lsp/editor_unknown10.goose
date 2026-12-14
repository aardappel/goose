// lsp: fixture for test/lsp_protocol.py: an enum's unknown variant offers
// its variants.
enum Shape { Circle, Square }

fn main() {
    let s = Shape.Sqare;
    print(s == Shape.Circle);
}

// lsp: error 6
// lsp: action 6 "Change to `Square`" -> "    let s = Shape.Square;"

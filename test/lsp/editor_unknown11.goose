// lsp: fixture for test/lsp_protocol.py: a match binder is in scope in its
// arm, for a "Change to" fix.
enum Shape { Circle { radius: i64 }, Square }

fn size(s: Shape) -> i64 {
    match s { Circle circle => circel.radius, _ => 1 }
}

fn main() { print(size(Shape.Square)); }

// lsp: error 6
// lsp: action 6 "Change to `circle`" -> "    match s { Circle circle => circle.radius, _ => 1 }"

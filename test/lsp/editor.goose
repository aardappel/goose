// lsp: fixture for test/lsp_protocol.py: document highlights, type
// definitions, prepare rename, and the quick fix and fix-all action for
// redundant `&`s; editor_unknown.goose has the fixes for unknown names.
struct Point {
    x: i64,
    y: i64,
}

enum Shape {
    Circle { r: i64 },
    Square,
}

type Points = Point[>..];

fn show(p: Point&) { print(p.x); }

fn make(x: i64) -> Point { Point { x: x, y: x } }

fn main() {
    let p = Point { x: 1, y: 2 };
    show(&p);
    show(&p);
    let q = make(3);
    var pts: Points = [];
    pts.push(q);
    for pt in pts { print(pt.y); }
    let s = Shape.Square;
    print(p.x + q.x);
    print(s == Shape.Square);
}

// lsp: highlight 21:9 4
// lsp: highlight 29:12 4
// lsp: highlight 5:5 6 3
// lsp: highlight 24:9 3
// lsp: typedef 24:9 -> 4:8
// lsp: typedef 25:9 -> 14:6
// lsp: typedef 27:9 -> 4:8
// lsp: typedef 28:9 -> 9:6
// lsp: typedef 24:13 -> 4:8
// lsp: typedef 16:9 -> 4:8
// lsp: typedef 18:4 -> 4:8
// lsp: typedef 29:13 -> none
// lsp: typedef 28:13 -> 9:6
// lsp: prepare 21:9 p
// lsp: prepare 18:4 make
// lsp: prepare 20:1 error
// lsp: prepare 26:9 error
// lsp: action 22 "Remove the redundant `&`" -> "    show(p);"
// lsp: action 23 "Remove the redundant `&`" -> "    show(p);"

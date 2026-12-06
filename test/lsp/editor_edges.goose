// lsp: fixture for test/lsp_protocol.py: the edges of the editor features:
// shadowing, fields of the same name on two structs, positions after a
// non-ASCII character, types through optionals, slices and generics, the
// cursor just after a name, and the redundant `&` of a `for` binding.
struct Point { x: i64, y: i64 }
struct Vec2 { x: f64, y: f64 }
struct Box<T> { v: T }
struct Msg { text: u8[], n: i64 }
enum Shape { Circle { r: i64 }, Square }

fn area(s: Shape) -> i64 {
    match s { Circle c => c.r * c.r * 3, _ => 1 }
}

fn pick(o: Point?) -> i64 { if o { return o.x; } 0 }

fn main() {
    let x = 1;
    let p = Point { x: x, y: 2 };
    let v = Vec2 { x: 1.0, y: 2.0 };
    if x > 0 {
        let x = 5;
        print(x);
    }
    var boxes: Box<i64>[>..] = [];
    boxes.push(Box { v: 3 });
    let flat: Point[] = [p, p];
    let sl: Point[:] = flat[0..1];
    var msgs: Msg[>..] = [];
    msgs.push(Msg { text: "hi", n: 1 });
    for &m in msgs { print(m.text); }
    let s = "é"; let q = p; print(s, q.x, v.x, x, pick(p), area(Shape.Square), boxes[0].v, sl[0].y);
}

// lsp: highlight 18:9 4
// lsp: highlight 22:13 2
// lsp: highlight 5:16 4 2
// lsp: highlight 6:15 3 2
// lsp: highlight 32:22 2
// lsp: highlight 19:10 5
// lsp: typedef 15:9 -> 5:8
// lsp: typedef 28:9 -> 5:8
// lsp: typedef 27:9 -> 5:8
// lsp: typedef 25:9 -> 7:8
// lsp: typedef 12:22 -> 9:14
// lsp: typedef 18:9 -> none
// lsp: typedef 11:9 -> 9:6
// lsp: prepare 32:22 q
// lsp: prepare 19:10 p
// lsp: prepare 5:16 x
// lsp: prepare 31:5 error
// lsp: hover 25:25 "type Box<i64>[>..]"
// lsp: hover 25:28 "type Box<i64>[>..]"
// lsp: action 31 "Remove the redundant `&`" -> "    for m in msgs { print(m.text); }"

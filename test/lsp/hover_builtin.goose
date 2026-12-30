// lsp: fixture for test/lsp_protocol.py: hover on what declares nothing:
// imports, builtin scalar types, and the suffixes of types.
import std;
import math;

struct Point {
    x: i64,
    y: f32,
}

fn sum_of(values: i64[:]) -> i64 { var s = 0; for v in values { s += v; } s }

fn first<T>(xs: T[:]) -> T? { if xs.len > 0 { return xs[0]; } null }

fn show(p: Point&) { print(p.x); }

fn main() {
    var pts: Point[>..] = [];
    pts.push(Point { x: 1, y: 2.0 });
    let fixed: u8[4] = [1, 2, 3, 4];
    var lim: i32[..8] = [];
    lim.push(3);
    let ok: bool = fixed[2] > 1;
    show(pts[0]);
    print(sum_of([1, 2, 3]) + fixed[2] as i64 + lim[0] as i64);
    print(sqrt(2.0), ok);
}

// lsp: hover 3:8 "import std;"
// lsp: hover 3:8 "The Goose standard library: `std`"
// lsp: hover 3:8 "**Functions**"
// lsp: hover 4:8 "libm, declared once per function"
// lsp: hover 7:8 "type i64"
// lsp: hover 7:8 "64-bit signed integer"
// lsp: hover 8:9 "single-precision"
// lsp: hover 23:13 "type bool"
// lsp: hover 25:61 "type i64"
// lsp: hover 18:19 "type Point[>..]"
// lsp: hover 18:21 "grow-only"
// lsp: hover 20:19 "fixed-size array of `4`"
// lsp: hover 21:21 "capacity `8`"
// lsp: hover 11:23 "type i64[:]"
// lsp: hover 13:27 "type T?"
// lsp: hover 13:27 "nullable reference"
// lsp: hover 15:17 "type Point&"
// lsp: nohover 23:25
// lsp: nohover 24:13
// lsp: nohover 25:29

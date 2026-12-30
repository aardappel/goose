// lsp: fixture for test/lsp_protocol.py: globals named where only a constant
// can stand (array sizes, fill counts, match patterns, const if, const for
// and const assert, an embed builtin's string) or as the array of a pool
// relative reference or an index type. Hover, definition, references and
// rename find each. Lines and columns are 1-based.
import std;
let Size = 4;
const Last = 9;
const Source = "helper.goose";
root struct World { items: i64[>..], names: u8[>..] }
var world = World { .. };
var pool: i64[>..] = [];
let table: i64[Size] = [0; Size];

struct Rec { name: u8[..Size], grid: i64[Size * 2], at: u32 in pool, link: i64&<u32 in world.items> }
enum Shape { Dot, Poly { pts: i64[Size] } }
type Row = i64[Size];

fn sum(xs: i64[Size]) -> i64[Size] { [xs[0]; Size] }
fn unused<T>(v: T) -> i64 {
    var buf: T[..Size] = [];
    buf.push(v);
    buf.len
}
fn pick(n: i64) -> i64 { match n { Size => 1, 5..Last => 2, _ => 0 } }
fn kind(s: Shape) -> i64 { match s { Dot => 1, Poly => 2 } }
fn constants<T>() {
    const if Size == 4 && same<T, i64[Size]> { print("four"); }
    const for <N> in [Size, Last] { print(N); }
    const assert Last > Size, "the last comes after";
}
// The const for's binding hides the global of its name.
fn hidden() {
    const for <Last> in [1, 2] { const if Last == 2 { print(Last); } }
}

fn main() {
    pool.push(7);
    world.items.push(8);
    let row: Row = sum(table);
    var copy: i64[table.len] = [0; table.len];
    print(row, copy, pick(4), kind(Shape.Dot), embed_file(Source).len > 0);
    constants<i64[4]>();
    hidden();
}

// lsp: references 7:5 16
// lsp: references 8:7 4
// lsp: references 9:7 2
// lsp: references 12:5 3
// lsp: references 11:5 3
// lsp: references 10:21 3
// lsp: references 13:5 4
// lsp: rename 7:5 Extent -> 16
// lsp: rename 15:42 Extent -> 16
// lsp: rename 15:64 runs -> 3
// lsp: rename 15:88 earth -> 3
// lsp: rename 15:94 cells -> 3
// lsp: rename 34:43 Renamed -> error
// lsp: definition 25:36 -> 7:5
// lsp: definition 29:29 -> 8:7
// lsp: definition 42:59 -> 9:7
// lsp: definition 15:94 -> 10:21
// lsp: definition 26:38 -> 16:14
// lsp: definition 34:43 -> none
// lsp: hover 15:42 "let Size: i64 = 4"
// lsp: hover 15:64 "var pool: i64[>..]"
// lsp: hover 15:94 "items: i64[>..]"
// lsp: hover 41:25 "builtin .len: i64"
// lsp: typedef 15:88 -> 10:13
// lsp: token 15:42 variable+readonly
// lsp: token 15:64 variable+none
// lsp: token 15:94 property
// lsp: highlight 8:7 4
// lsp: selection 15:42 -> 15:42-15:50

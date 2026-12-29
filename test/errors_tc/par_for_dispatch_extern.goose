// error: dispatch calls an extern fn not declared pure
// Any case the helper dispatches to may run in the marked loop (§11.3).
enum Shape { Wide { n: i64 }, Thin { n: i64 } }
extern fn grab(w: Shape.Wide) -> i64 = "w_grab";
fn grab(t: Shape.Thin) -> i64 { t.n }
fn dispatch(s: Shape) -> i64 { grab(s) }
fn main() {
    let s: Shape = Shape.Wide { n: 10 };
    var a: i64[4] = [0; 4];
    par for i in a.len { a[i] = dispatch(s); }
    print(a);
}

// error: linear qualifies a reference, a slice, a struct or an integer handle, not E..
// Resolving a variable-mode alias (`LA..`) keeps `linear` from the alias chain.
enum E { A, B { x: i64 } }
type LA = linear E;

fn main() {
    let v: LA.. = E.A;
    print(v == E.A);
}

// error: unknown type: Wobble
// A struct literal whose type names nothing reports the unknown type, as a
// declaration's type does, and not that no value of it could be constructed.
fn main() {
    var r = Wobble { 5 };
    print(r);
}

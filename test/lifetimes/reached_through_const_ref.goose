// A holder type whose reference points to a const value: each walk loads
// the pointee into a fresh node, so the cached answer of a second shrink's
// question equals the walk's only up to TypeEq.
var g: i64[>..] = [1];
struct View<T> { at: T& }
fn main() {
    var views: View<const i64>[>..] = [];
    g.clear();
    g.clear();
    print(views.len);
}

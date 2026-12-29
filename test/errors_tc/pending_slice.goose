// error: the element type of this array is not known yet
fn main() {
    var xs = [];
    let view = xs[..];
    xs.push(1);
    for x in view { print(1); }
}

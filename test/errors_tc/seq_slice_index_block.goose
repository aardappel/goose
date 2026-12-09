// error: is sliced from an index other than 0 only at the index of a `for` over it, in that loop's own body
// A trailing block is a function value, which the function it is passed to
// may call when it likes (§3.10).
fn twice<F: fn()>() { F(); F(); }
fn main() {
    var ws: u8[][>..] = [];
    ws.push("a");
    for w, i in ws { twice() { print(ws[i..]); } }
}

// dump-runtime: the branches of a discarded if may have different types.
fn discard(c: bool) {
    if c { 42 } else { print("discarded"); };
}

fn main() {
    discard(true);
    discard(false);
}

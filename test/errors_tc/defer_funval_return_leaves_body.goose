// error: return cannot leave a defer body (§6.6)
fn run_in_defer<F: fn()>() {
    defer { F(); }
}

fn main() {
    run_in_defer() { return; };
}

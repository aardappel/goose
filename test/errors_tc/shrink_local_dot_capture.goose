// error: cannot clear data while view is still used
// A dot call can reach a local function that captures the view.
fn main() {
    var data: u8[>..] = [1, 2];
    let view = data[0..1];
    fn inspect(n: i64) { print(view.len + n); }
    fn run_it() { let x: i64 = 1; x.inspect(); }
    data.clear();
    run_it();
}
